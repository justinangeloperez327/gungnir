#pragma once

// Internal to the HTTP server implementation; split across the
// translation units in this directory. Not installed.

#include <gungnir/http/server.hpp>

#ifdef GUNGNIR_WITH_HTTP2
#include "../http2_session.hpp"
#include <nghttp2/nghttp2.h>
#endif

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <coroutine>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include <gungnir/core/timer.hpp>
#include <gungnir/http/message.hpp>
#include "../header_fields.hpp"
#include <gungnir/http/websocket.hpp>
#include <gungnir/observability/metrics.hpp>
#include <gungnir/observability/trace.hpp>
#include <gungnir/observability/propagation.hpp>
#include <gungnir/view/runtime.hpp>
#include <gungnir/routing/router.hpp>

#ifdef GUNGNIR_WITH_TLS
#include <openssl/err.h>
#include <openssl/ssl.h>
#endif

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace gungnir::http::detail {

namespace server_internal {

constexpr int listen_backlog = 256;
constexpr int reactor_poll_timeout_ms = 100;

#ifdef GUNGNIR_WITH_TLS

using SslContext =
    std::unique_ptr<
        SSL_CTX,
        decltype(&SSL_CTX_free)
    >;

using SslConnection =
    std::unique_ptr<
        SSL,
        decltype(&SSL_free)
    >;

[[nodiscard]]
std::string openssl_error(
    std::string_view prefix
);

[[nodiscard]]
bool alpn_contains(
    const unsigned char* protocols,
    unsigned int protocols_length,
    std::string_view expected
) noexcept;

int select_alpn(
    SSL*,
    const unsigned char** output,
    unsigned char* output_length,
    const unsigned char* input,
    unsigned int input_length,
    void* context
) noexcept;

[[nodiscard]]
SslContext make_tls_context(
    const TlsOptions& options
);

#endif

class HeaderLimitError final :
    public std::length_error {
public:
    HeaderLimitError()
        : std::length_error(
            "HTTP request headers are too large"
          ) {}
};

#ifdef _WIN32
using NativeSocket = SOCKET;
using PollFd = WSAPOLLFD;
constexpr NativeSocket invalid_socket =
    INVALID_SOCKET;
constexpr short poll_read_event =
    POLLRDNORM;
constexpr short poll_write_event =
    POLLWRNORM;

void close_socket(
    NativeSocket socket
) noexcept;

bool set_non_blocking(
    NativeSocket socket
) noexcept;

int socket_error() noexcept;

bool would_block(
    int error
) noexcept;

bool interrupted(
    int error
) noexcept;

int poll_sockets(
    PollFd* descriptors,
    std::size_t count,
    int timeout
);

class SocketRuntime {
public:
    SocketRuntime() {
        WSADATA data{};

        if (
            WSAStartup(
                MAKEWORD(2, 2),
                &data
            ) != 0
        ) {
            throw std::runtime_error(
                "Unable to initialize WinSock"
            );
        }
    }

    ~SocketRuntime() {
        WSACleanup();
    }
};
#else
using NativeSocket = int;
using PollFd = pollfd;
constexpr NativeSocket invalid_socket = -1;
constexpr short poll_read_event = POLLIN;
constexpr short poll_write_event = POLLOUT;

void close_socket(
    NativeSocket socket
) noexcept;

bool set_non_blocking(
    NativeSocket socket
) noexcept;

int socket_error() noexcept;

bool would_block(
    int error
) noexcept;

bool interrupted(
    int error
) noexcept;

int poll_sockets(
    PollFd* descriptors,
    std::size_t count,
    int timeout
);

class SocketRuntime {};
#endif

class WakeState {
public:
    WakeState() {
        receiver_ = ::socket(
            AF_INET,
            SOCK_DGRAM,
            IPPROTO_UDP
        );

        if (
            receiver_ ==
            invalid_socket
        ) {
            throw std::runtime_error(
                "Unable to create HTTP reactor wake receiver"
            );
        }

        sender_ = ::socket(
            AF_INET,
            SOCK_DGRAM,
            IPPROTO_UDP
        );

        if (
            sender_ ==
            invalid_socket
        ) {
            close_socket(receiver_);
            receiver_ = invalid_socket;

            throw std::runtime_error(
                "Unable to create HTTP reactor wake sender"
            );
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr =
            htonl(INADDR_LOOPBACK);
        address.sin_port = 0;

        if (
            ::bind(
                receiver_,
                reinterpret_cast<
                    const sockaddr*
                >(&address),
#ifdef _WIN32
                static_cast<int>(
                    sizeof(address)
                )
#else
                static_cast<socklen_t>(
                    sizeof(address)
                )
#endif
            ) != 0
        ) {
            fail(
                "Unable to bind HTTP reactor wake receiver"
            );
        }

#ifdef _WIN32
        int length =
            static_cast<int>(
                sizeof(address)
            );
#else
        socklen_t length =
            static_cast<socklen_t>(
                sizeof(address)
            );
#endif

        if (
            getsockname(
                receiver_,
                reinterpret_cast<
                    sockaddr*
                >(&address),
                &length
            ) != 0
        ) {
            fail(
                "Unable to inspect HTTP reactor wake receiver"
            );
        }

        if (
            ::connect(
                sender_,
                reinterpret_cast<
                    const sockaddr*
                >(&address),
#ifdef _WIN32
                static_cast<int>(
                    sizeof(address)
                )
#else
                static_cast<socklen_t>(
                    sizeof(address)
                )
#endif
            ) != 0
        ) {
            fail(
                "Unable to connect HTTP reactor wake sender"
            );
        }

        if (
            !set_non_blocking(receiver_) ||
            !set_non_blocking(sender_)
        ) {
            fail(
                "Unable to configure HTTP reactor wake sockets"
            );
        }

        active_ = true;
    }

    ~WakeState() {
        shutdown();
    }

    WakeState(const WakeState&) = delete;
    WakeState& operator=(const WakeState&) = delete;

    [[nodiscard]]
    NativeSocket reader()
        const noexcept {
        return receiver_;
    }

    void notify() noexcept {
        std::lock_guard lock{
            mutex_
        };

        if (!active_) {
            return;
        }

        constexpr char value = 1;

#ifdef _WIN32
        static_cast<void>(
            ::send(
                sender_,
                &value,
                1,
                0
            )
        );
#else
        static_cast<void>(
            ::send(
                sender_,
                &value,
                1,
                0
            )
        );
#endif
    }

    void drain() noexcept {
        char buffer[64];

        while (true) {
#ifdef _WIN32
            const auto received =
                ::recv(
                    receiver_,
                    buffer,
                    static_cast<int>(
                        sizeof(buffer)
                    ),
                    0
                );
#else
            const auto received =
                ::recv(
                    receiver_,
                    buffer,
                    sizeof(buffer),
                    0
                );
#endif

            if (received > 0) {
                continue;
            }

            if (received == 0) {
                return;
            }

            const auto error =
                socket_error();

            if (interrupted(error)) {
                continue;
            }

            return;
        }
    }

    void shutdown() noexcept {
        std::lock_guard lock{
            mutex_
        };

        if (!active_) {
            return;
        }

        active_ = false;

        close_socket(receiver_);
        close_socket(sender_);

        receiver_ = invalid_socket;
        sender_ = invalid_socket;
    }

private:
    [[noreturn]]
    void fail(
        const char* message
    ) {
        close_socket(receiver_);
        close_socket(sender_);

        receiver_ = invalid_socket;
        sender_ = invalid_socket;

        throw std::runtime_error(
            message
        );
    }

    std::mutex mutex_;
    NativeSocket receiver_{
        invalid_socket
    };
    NativeSocket sender_{
        invalid_socket
    };
    bool active_{false};
};

void wake_timer_pump(
    void* context
) noexcept;

using Clock =
    std::chrono::steady_clock;

std::string lowercase(
    std::string_view value
);

std::size_t request_content_length(
    std::string_view headers
);

std::optional<std::size_t>
request_size(
    const std::string& buffer,
    const RuntimeOptions& options
);

bool raw_http_1_0(
    std::string_view raw
) noexcept;

bool keep_alive_for(
    std::string_view raw,
    const Request& request,
    const RuntimeOptions& options,
    std::size_t served
);

NativeSocket make_listener(
    const std::string& host,
    std::uint16_t port
);

std::uint16_t socket_port(
    NativeSocket socket
);

std::string socket_ip(
    const sockaddr_storage& address
);

Response error_response(
    int status,
    std::string body
);

Response overload_response();

void record_overload() noexcept;

struct PendingDispatch {
    PendingDispatch(
        Request value,
        CancellationSource source,
        std::shared_ptr<view::Engine>
            value_view_engine
    )
        : request(
            std::move(value)
          ),
          cancellation(
            std::move(source)
          ),
          view_engine(
            std::move(
                value_view_engine
            )
          ),
          span(
            observability::
                global_tracer()
                ->start_span(
                    "http.server.request",
                    {
                        {
                            "http.request.method",
                            std::string{
                                to_string(
                                    request.method()
                                )
                            }
                        },
                        {
                            "url.path",
                            std::string{
                                request.path()
                            }
                        }
                    },
                    observability::parse_traceparent(request.header("traceparent"))
                        .value_or(observability::TraceContext{})
                )
          ) {}

    void cancel() noexcept {
        cancellation.cancel();
    }

    [[nodiscard]]
    CancellationToken token()
        const noexcept {
        return cancellation.token();
    }

    Request request;
    CancellationSource cancellation;
    std::shared_ptr<view::Engine>
        view_engine;
    observability::Span span;
    Clock::time_point metric_started{
        Clock::now()
    };
    std::optional<Response> response;
    std::exception_ptr exception;
    std::atomic_bool ready{false};
    bool keep_alive{false};
    bool omit_body{false};
};

struct PendingStreamChunk {
    explicit PendingStreamChunk(
        std::shared_ptr<BodyStream>
            value_stream
    )
        : stream(
            std::move(
                value_stream
            )
          ) {}

    std::shared_ptr<BodyStream>
        stream;
    BodyStream::Chunk chunk;
    std::exception_ptr exception;
    std::atomic_bool ready{false};
};

struct PendingWebSocketMessage {
    explicit PendingWebSocketMessage(
        std::shared_ptr<WebSocketSession>
            value_session
    )
        : session(
            std::move(
                value_session
            )
          ) {}

    std::shared_ptr<WebSocketSession>
        session;
    WebSocketSession::Reply reply;
    std::exception_ptr exception;
    std::atomic_bool ready{false};
};

#ifdef GUNGNIR_WITH_HTTP2
struct PendingHttp2Dispatch {
    std::int32_t stream_id{0};
    std::shared_ptr<PendingDispatch>
        pending;
};

struct PendingHttp2Stream {
    std::int32_t stream_id{0};
    std::shared_ptr<PendingDispatch>
        request;
    std::shared_ptr<BodyStream>
        stream;
    std::shared_ptr<PendingStreamChunk>
        pending;
    bool waiting_for_drain{false};
    bool finished{false};
};
#endif

class DispatchTracker {
public:
    void begin() {
        std::lock_guard lock{
            mutex_
        };

        ++active_;
    }

    void finish() noexcept {
        {
            std::lock_guard lock{
                mutex_
            };

            if (active_ > 0) {
                --active_;
            }
        }

        ready_.notify_all();
    }

    void wait() {
        std::unique_lock lock{
            mutex_
        };

        ready_.wait(
            lock,
            [this] {
                return active_ == 0;
            }
        );
    }

    [[nodiscard]]
    std::size_t active()
        const noexcept {
        std::lock_guard lock{
            mutex_
        };

        return active_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::size_t active_{0};
};

class DetachedTask {
public:
    struct promise_type {
        [[nodiscard]]
        DetachedTask
        get_return_object()
            const noexcept {
            return {};
        }

        [[nodiscard]]
        std::suspend_never
        initial_suspend()
            const noexcept {
            return {};
        }

        [[nodiscard]]
        std::suspend_never
        final_suspend()
            const noexcept {
            return {};
        }

        void return_void()
            const noexcept {}

        void unhandled_exception()
            const noexcept {
            std::terminate();
        }
    };
};

DetachedTask settle_dispatch(
    Task<Response> task,
    std::shared_ptr<PendingDispatch> pending,
    std::shared_ptr<WakeState> wakeup,
    std::shared_ptr<DispatchTracker> dispatches
);

DetachedTask settle_stream_chunk(
    Task<BodyStream::Chunk> task,
    std::shared_ptr<
        PendingStreamChunk
    > pending,
    std::shared_ptr<WakeState> wakeup,
    std::shared_ptr<DispatchTracker>
        dispatches
);

DetachedTask settle_websocket_message(
    Task<WebSocketSession::Reply> task,
    std::shared_ptr<
        PendingWebSocketMessage
    > pending,
    std::shared_ptr<WakeState> wakeup,
    std::shared_ptr<DispatchTracker>
        dispatches
);

struct ConnectionState {
    NativeSocket socket{invalid_socket};
    std::string client_ip;
    std::string input;
    std::string output;
    std::size_t output_offset{0};
    std::size_t requests_served{0};
    Clock::time_point phase_started{
        Clock::now()
    };
    Clock::time_point last_activity{
        Clock::now()
    };
    std::shared_ptr<PendingDispatch> pending;
    std::shared_ptr<PendingDispatch>
        stream_request;
    std::shared_ptr<BodyStream>
        stream;
    std::shared_ptr<PendingStreamChunk>
        pending_stream;
    bool stream_terminal_queued{false};

    std::shared_ptr<PendingDispatch>
        websocket_request;
    std::shared_ptr<WebSocketSession>
        websocket;
    std::shared_ptr<PendingWebSocketMessage>
        pending_websocket;
    std::optional<WebSocketOpcode>
        websocket_fragment_opcode;
    std::string websocket_fragment;
    bool websocket_close_sent{false};
    bool websocket_close_received{false};

#ifdef GUNGNIR_WITH_HTTP2
    std::shared_ptr<Http2Session>
        http2;
    std::vector<PendingHttp2Dispatch>
        pending_http2;
    std::vector<PendingHttp2Stream>
        http2_streams;
    bool http2_going_away{false};
#endif

#ifdef GUNGNIR_WITH_TLS
    SslConnection tls{
        nullptr,
        &SSL_free
    };
    bool tls_handshake_complete{false};
    bool tls_shutdown_pending{false};
    bool tls_want_read{false};
    bool tls_want_write{false};
#endif

    bool close_after_write{false};
    bool closing{false};
};

void close_connection(
    ConnectionState& connection
) noexcept;

} // namespace server_internal

using namespace server_internal;

class Server::Impl {
public:
    explicit Impl(
        routing::Router& value,
        RuntimeOptions value_options
    );

    ~Impl();

    void listen(
        std::string host,
        std::uint16_t port,
        CancellationToken cancellation
    );

    void stop() noexcept;

    void configure(
        RuntimeOptions value
    );

    void set_view_engine(
        std::shared_ptr<view::Engine>
            value
    );

    void prepare_tls_context();

#ifdef GUNGNIR_WITH_TLS
    [[nodiscard]]
    bool attach_tls(
        ConnectionState& connection
    ) noexcept;

    [[nodiscard]]
    bool tls_handshake_ready(
        ConnectionState& connection
    ) noexcept;
#endif

    void graceful_close(
        ConnectionState& connection
    ) noexcept;

#ifdef GUNGNIR_WITH_TLS
    void tls_shutdown_ready(
        ConnectionState& connection
    ) noexcept;
#endif

    enum class IoState {
        progress,
        would_block,
        closed,
        error
    };

    struct IoResult {
        IoState state{
            IoState::error
        };
        std::size_t count{0};
    };

    [[nodiscard]]
    IoResult receive_bytes(
        ConnectionState& connection,
        char* buffer,
        std::size_t capacity
    ) noexcept;

    [[nodiscard]]
    IoResult send_bytes(
        ConnectionState& connection,
        const char* data,
        std::size_t size
    ) noexcept;

    [[nodiscard]]
    static std::string websocket_upgrade_response(
        const WebSocketHandshake& handshake
    );

    [[nodiscard]]
    static std::string websocket_close_payload(
        std::uint16_t code,
        std::string_view reason = {}
    );

    void websocket_fail(
        ConnectionState& connection,
        std::uint16_t code,
        std::string_view reason
    ) noexcept;

    void dispatch_websocket_message(
        ConnectionState& connection,
        WebSocketMessage message
    ) noexcept;

    void process_websocket_buffer(
        ConnectionState& connection
    ) noexcept;

    void websocket_read_ready(
        ConnectionState& connection
    ) noexcept;

    void complete_ready_websocket(
        ConnectionState& connection
    ) noexcept;

#ifdef GUNGNIR_WITH_HTTP2
    void flush_http2_output(
        ConnectionState& connection
    ) noexcept;

    void dispatch_http2_requests(
        ConnectionState& connection
    ) noexcept;

    void request_http2_stream_chunk(
        ConnectionState& connection,
        PendingHttp2Stream& stream
    ) noexcept;

    void complete_ready_http2_streams(
        ConnectionState& connection
    ) noexcept;

    void complete_ready_http2(
        ConnectionState& connection
    ) noexcept;

    void http2_read_ready(
        ConnectionState& connection
    ) noexcept;
#endif

    void reactor_loop();
    void begin_drain(std::optional<Clock::time_point>& drain_deadline, Clock::time_point now);
    bool expire_drain(const std::optional<Clock::time_point>& drain_deadline, Clock::time_point now);
    void append_connection_descriptors(std::vector<PollFd>& descriptors);
    void service_ready_connections(std::vector<PollFd>& descriptors, std::size_t offset, std::size_t count);

    void accept_ready();

    void read_ready(
        ConnectionState& connection
    ) noexcept;

    void request_stream_chunk(
        ConnectionState& connection
    ) noexcept;

    void complete_ready_stream(
        ConnectionState& connection
    ) noexcept;

    void complete_ready_handler(
        ConnectionState& connection
    ) noexcept;

    void complete_ready_handlers()
        noexcept;

    void prepare_response(
        ConnectionState& connection
    );

    void write_ready(
        ConnectionState& connection
    ) noexcept;

    void queue_error(
        ConnectionState& connection,
        int status,
        std::string body
    ) noexcept;

    void expire_connections(
        Clock::time_point now
    ) noexcept;

    void remove_closed();

    void close_all() noexcept;

    void publish_connection_gauge()
        noexcept;

    void validate_options() const;

    SocketRuntime socket_runtime;
    std::shared_ptr<WakeState> wakeup{
        std::make_shared<WakeState>()
    };
    std::shared_ptr<DispatchTracker> dispatches{
        std::make_shared<DispatchTracker>()
    };
    routing::Router& router;
    RuntimeOptions options;

#ifdef GUNGNIR_WITH_TLS
    SslContext tls_context{
        nullptr,
        &SSL_CTX_free
    };
#endif

    std::shared_ptr<view::Engine>
        view_engine;
    // running controls admission/draining; active covers the whole listen
    // lifecycle until connections and cooperative dispatches have finished.
    std::atomic_bool running{false};
    std::atomic_bool active{false};
    std::atomic<NativeSocket> listener{
        invalid_socket
    };
    std::atomic<std::uint16_t> bound{0};
    std::uint64_t timer_pump_token{0};
    std::vector<ConnectionState> connections;
};

} // namespace gungnir::http::detail
