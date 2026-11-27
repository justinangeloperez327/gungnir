#include "internal.hpp"

namespace gungnir::http::detail {

namespace server_internal {

#if defined(_WIN32)

void close_socket(
    NativeSocket socket
) noexcept {
    if (socket != invalid_socket) {
        closesocket(socket);
    }
}

bool set_non_blocking(
    NativeSocket socket
) noexcept {
    u_long enabled = 1;

    return
        ioctlsocket(
            socket,
            FIONBIO,
            &enabled
        ) == 0;
}

int socket_error() noexcept {
    return WSAGetLastError();
}

bool would_block(
    int error
) noexcept {
    return error == WSAEWOULDBLOCK;
}

bool interrupted(
    int error
) noexcept {
    return error == WSAEINTR;
}

int poll_sockets(
    PollFd* descriptors,
    std::size_t count,
    int timeout
) {
    if (
        count >
        static_cast<std::size_t>(
            std::numeric_limits<ULONG>::max()
        )
    ) {
        throw std::length_error(
            "HTTP reactor descriptor count exceeds WSAPoll capacity"
        );
    }

    return WSAPoll(
        descriptors,
        static_cast<ULONG>(count),
        timeout
    );
}

#endif

#if !(defined(_WIN32))

void close_socket(
    NativeSocket socket
) noexcept {
    if (socket != invalid_socket) {
        ::close(socket);
    }
}

bool set_non_blocking(
    NativeSocket socket
) noexcept {
    const auto flags =
        fcntl(
            socket,
            F_GETFL,
            0
        );

    if (flags < 0) {
        return false;
    }

    return
        fcntl(
            socket,
            F_SETFL,
            flags | O_NONBLOCK
        ) == 0;
}

int socket_error() noexcept {
    return errno;
}

bool would_block(
    int error
) noexcept {
    return
        error == EAGAIN ||
        error == EWOULDBLOCK;
}

bool interrupted(
    int error
) noexcept {
    return error == EINTR;
}

int poll_sockets(
    PollFd* descriptors,
    std::size_t count,
    int timeout
) {
    return ::poll(
        descriptors,
        static_cast<nfds_t>(count),
        timeout
    );
}

#endif

void wake_timer_pump(
    void* context
) noexcept {
    if (context == nullptr) {
        return;
    }

    static_cast<WakeState*>(
        context
    )->notify();
}

NativeSocket make_listener(
    const std::string& host,
    std::uint16_t port
) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags =
        host.empty()
        ? AI_PASSIVE
        : 0;

    addrinfo* addresses = nullptr;

    const auto service =
        std::to_string(port);

    const auto status =
        getaddrinfo(
            host.empty()
                ? nullptr
                : host.c_str(),
            service.c_str(),
            &hints,
            &addresses
        );

    if (
        status != 0 ||
        addresses == nullptr
    ) {
        throw std::runtime_error(
            "Unable to resolve HTTP listen address"
        );
    }

    NativeSocket listener =
        invalid_socket;

    for (
        auto* current = addresses;
        current != nullptr;
        current = current->ai_next
    ) {
        const auto candidate =
            ::socket(
                current->ai_family,
                current->ai_socktype,
                current->ai_protocol
            );

        if (
            candidate ==
            invalid_socket
        ) {
            continue;
        }

        int enabled = 1;

#ifdef _WIN32
        static_cast<void>(
            setsockopt(
                candidate,
                SOL_SOCKET,
                SO_REUSEADDR,
                reinterpret_cast<
                    const char*
                >(&enabled),
                static_cast<int>(
                    sizeof(enabled)
                )
            )
        );
#else
        static_cast<void>(
            setsockopt(
                candidate,
                SOL_SOCKET,
                SO_REUSEADDR,
                &enabled,
                static_cast<socklen_t>(
                    sizeof(enabled)
                )
            )
        );
#endif

        if (
            ::bind(
                candidate,
                current->ai_addr,
#ifdef _WIN32
                static_cast<int>(
                    current->ai_addrlen
                )
#else
                current->ai_addrlen
#endif
            ) == 0 &&
            ::listen(
                candidate,
                listen_backlog
            ) == 0 &&
            set_non_blocking(
                candidate
            )
        ) {
            listener = candidate;
            break;
        }

        close_socket(
            candidate
        );
    }

    freeaddrinfo(
        addresses
    );

    if (
        listener ==
        invalid_socket
    ) {
        throw std::runtime_error(
            "Unable to bind non-blocking HTTP listener"
        );
    }

    return listener;
}

std::uint16_t socket_port(
    NativeSocket socket
) {
    sockaddr_storage address{};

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
            socket,
            reinterpret_cast<
                sockaddr*
            >(&address),
            &length
        ) != 0
    ) {
        throw std::runtime_error(
            "Unable to inspect HTTP listener address"
        );
    }

    if (
        address.ss_family ==
        AF_INET
    ) {
        const auto* value =
            reinterpret_cast<
                const sockaddr_in*
            >(&address);

        return ntohs(
            value->sin_port
        );
    }

    if (
        address.ss_family ==
        AF_INET6
    ) {
        const auto* value =
            reinterpret_cast<
                const sockaddr_in6*
            >(&address);

        return ntohs(
            value->sin6_port
        );
    }

    throw std::runtime_error(
        "Unsupported HTTP listener address family"
    );
}

std::string socket_ip(
    const sockaddr_storage& address
) {
    char buffer[INET6_ADDRSTRLEN]{};

    if (
        address.ss_family ==
        AF_INET
    ) {
        const auto* value =
            reinterpret_cast<
                const sockaddr_in*
            >(&address);

        if (
            inet_ntop(
                AF_INET,
                &value->sin_addr,
                buffer,
                sizeof(buffer)
            )
        ) {
            return buffer;
        }
    }

    if (
        address.ss_family ==
        AF_INET6
    ) {
        const auto* value =
            reinterpret_cast<
                const sockaddr_in6*
            >(&address);

        if (
            inet_ntop(
                AF_INET6,
                &value->sin6_addr,
                buffer,
                sizeof(buffer)
            )
        ) {
            return buffer;
        }
    }

    return {};
}


} // namespace server_internal

} // namespace gungnir::http::detail
