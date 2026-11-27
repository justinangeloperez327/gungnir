#include "internal.hpp"

namespace gungnir::http::detail {

Server::Impl::Impl(
    routing::Router& value,
    RuntimeOptions value_options
)
    : router(value),
      options(
        std::move(
            value_options
        )
      ) {
    validate_options();
}

Server::Impl::~Impl() {
    stop();
    close_all();
    dispatches->wait();
    wakeup->shutdown();
}

auto Server::Impl::listen(
    std::string host,
    std::uint16_t port,
    CancellationToken cancellation
) -> void {
    bool expected = false;

    if (
        !active.compare_exchange_strong(
            expected,
            true,
            std::memory_order_acq_rel
        )
    ) {
        throw std::logic_error(
            "Gungnir HTTP server is already active"
        );
    }

    struct ActiveReset {
        std::atomic_bool& active;

        ~ActiveReset() {
            active.store(
                false,
                std::memory_order_release
            );
        }
    } active_reset{active};

    running.store(
        true,
        std::memory_order_release
    );

    bound.store(0);

    const auto cancellation_registration =
        cancellation.on_cancel(
            [this] {
                stop();
            }
        );

    static_cast<void>(
        cancellation_registration
    );

    if (!running.load()) {
        return;
    }

    try {
        prepare_tls_context();

        const auto socket =
            make_listener(
                host,
                port
            );

        listener.store(socket);
        bound.store(
            socket_port(socket)
        );

        timer_pump_token =
            ::gungnir::detail::
                attach_timer_pump(
                    wakeup.get(),
                    &wake_timer_pump
                );

        reactor_loop();

        ::gungnir::detail::
            detach_timer_pump(
                timer_pump_token
            );

        timer_pump_token = 0;
    } catch (...) {
        ::gungnir::detail::
            detach_timer_pump(
                timer_pump_token
            );

        timer_pump_token = 0;
        running.store(false);

        const auto socket =
            listener.exchange(
                invalid_socket
            );

        close_socket(socket);
        bound.store(0);
        close_all();
        dispatches->wait();
        throw;
    }

    const auto socket =
        listener.exchange(
            invalid_socket
        );

    close_socket(socket);
    close_all();
    dispatches->wait();
    bound.store(0);
    running.store(false);
}

auto Server::Impl::stop() noexcept -> void {
    running.store(false);
    wakeup->notify();
}

auto Server::Impl::configure(
    RuntimeOptions value
) -> void {
    if (active.load(std::memory_order_acquire)) {
        throw std::logic_error(
            "HTTP runtime options cannot change while the server is active"
        );
    }

    const auto previous =
        options;

    options =
        std::move(value);

    try {
        validate_options();
    } catch (...) {
        options = previous;
        throw;
    }
}

auto Server::Impl::set_view_engine(
    std::shared_ptr<view::Engine>
        value
) -> void {
    if (active.load(std::memory_order_acquire)) {
        throw std::logic_error(
            "HTTP view engine cannot change while the server is active"
        );
    }

    view_engine =
        std::move(value);
}

auto Server::Impl::expire_connections(
    Clock::time_point now
) noexcept -> void {
    for (
        auto& connection :
        connections
    ) {
        if (connection.closing) {
            continue;
        }

#ifdef GUNGNIR_WITH_HTTP2
        if (connection.http2) {
            auto& pending =
                connection.pending_http2;

            for (
                auto iterator =
                    pending.begin();
                iterator !=
                    pending.end();
            ) {
                if (
                    !iterator->pending ||
                    now -
                        iterator->pending
                            ->metric_started <
                        options
                            .request_timeout
                ) {
                    ++iterator;
                    continue;
                }

                iterator->pending
                    ->cancel();

                try {
                    connection.http2
                        ->reset_stream(
                            iterator
                                ->stream_id,
                            NGHTTP2_CANCEL
                        );
                } catch (...) {
                    close_connection(
                        connection
                    );

                    break;
                }

                iterator =
                    pending.erase(
                        iterator
                    );
            }

            if (connection.closing) {
                continue;
            }

            flush_http2_output(
                connection
            );

            if (
                pending.empty() &&
                connection.http2
                    ->active_streams() ==
                    0 &&
                connection.output.empty() &&
                now -
                    connection.last_activity >=
                    options.idle_timeout
            ) {
                graceful_close(
                    connection
                );
            }

            continue;
        }
#endif

        if (connection.pending) {
            if (
                now -
                    connection.phase_started >=
                options.request_timeout
            ) {
                close_connection(
                    connection
                );
            }

            continue;
        }

        if (
            connection.pending_websocket
        ) {
            if (
                now -
                    connection.phase_started >=
                options
                    .websocket_message_timeout
            ) {
                if (
                    connection
                        .websocket_request
                ) {
                    connection
                        .websocket_request
                        ->cancel();
                }

                close_connection(
                    connection
                );
            }

            continue;
        }

        if (
            connection.pending_stream
        ) {
            if (
                now -
                    connection.phase_started >=
                options.stream_chunk_timeout
            ) {
                close_connection(
                    connection
                );
            }

            continue;
        }

        if (
            !connection.output.empty()
        ) {
            if (
                now -
                    connection.phase_started >=
                options.write_timeout
            ) {
                close_connection(
                    connection
                );
            }

            continue;
        }

        if (
            connection.input.empty() &&
            connection.requests_served > 0
        ) {
            if (
                now -
                    connection.last_activity >=
                options.idle_timeout
            ) {
                close_connection(
                    connection
                );
            }

            continue;
        }

        if (
            now -
                connection.phase_started >=
            options.read_timeout
        ) {
            close_connection(
                connection
            );
        }
    }
}

auto Server::Impl::remove_closed() -> void {
    connections.erase(
        std::remove_if(
            connections.begin(),
            connections.end(),
            [](const auto& connection) {
                return
                    connection.closing ||
                    connection.socket ==
                        invalid_socket;
            }
        ),
        connections.end()
    );

    publish_connection_gauge();
}

auto Server::Impl::close_all() noexcept -> void {
    for (
        auto& connection :
        connections
    ) {
        close_connection(
            connection
        );
    }

    connections.clear();

    publish_connection_gauge();

    const auto socket =
        listener.exchange(
            invalid_socket
        );

    close_socket(socket);
}

auto Server::Impl::publish_connection_gauge() noexcept -> void {
    try {
        observability::
            global_meter()
            ->gauge(
                "http.server.connection.active"
            )
            .set(
                static_cast<double>(
                    connections.size()
                )
            );
    } catch (...) {
    }
}

auto Server::Impl::validate_options() const -> void {
    if (
        options.max_request_bytes == 0
    ) {
        throw std::invalid_argument(
            "HTTP max_request_bytes must be greater than zero"
        );
    }

    if (
        options.max_header_bytes == 0 ||
        options.max_header_bytes >
            options.max_request_bytes
    ) {
        throw std::invalid_argument(
            "HTTP max_header_bytes must be between one and max_request_bytes"
        );
    }

    if (
        options.max_connections == 0
    ) {
        throw std::invalid_argument(
            "HTTP max_connections must be greater than zero"
        );
    }

    if (
        options.max_active_dispatches == 0
    ) {
        throw std::invalid_argument(
            "HTTP max_active_dispatches must be greater than zero"
        );
    }

    if (
        options.max_requests_per_connection ==
        0
    ) {
        throw std::invalid_argument(
            "HTTP max_requests_per_connection must be greater than zero"
        );
    }

    if (
        options.max_stream_chunk_bytes ==
        0
    ) {
        throw std::invalid_argument(
            "HTTP max_stream_chunk_bytes must be greater than zero"
        );
    }

    if (
        options.max_websocket_message_bytes ==
        0
    ) {
        throw std::invalid_argument(
            "HTTP max_websocket_message_bytes must be greater than zero"
        );
    }

    if (
        options.read_timeout.count() <= 0 ||
        options.write_timeout.count() <= 0 ||
        options.idle_timeout.count() <= 0 ||
        options.request_timeout.count() <= 0 ||
        options.stream_chunk_timeout.count() <= 0 ||
        options.websocket_message_timeout.count() <= 0 ||
        options.shutdown_timeout.count() <= 0
    ) {
        throw std::invalid_argument(
            "HTTP runtime timeouts must be greater than zero"
        );
    }

    if (options.http2) {
        if (
            options.http2
                ->max_concurrent_streams ==
            0
        ) {
            throw std::invalid_argument(
                "HTTP/2 max_concurrent_streams must be greater than zero"
            );
        }

        if (
            options.http2
                ->max_header_list_bytes ==
            0
        ) {
            throw std::invalid_argument(
                "HTTP/2 max_header_list_bytes must be greater than zero"
            );
        }

#ifndef GUNGNIR_WITH_HTTP2
        throw std::logic_error(
            "HTTP/2 runtime configuration requires a GUNGNIR_WITH_HTTP2 build"
        );
#endif
    }

    if (options.tls) {
        const auto& tls =
            *options.tls;

        if (
            tls.certificate_chain.empty() ||
            tls.private_key.empty()
        ) {
            throw std::invalid_argument(
                "TLS certificate_chain and private_key are required"
            );
        }

        if (
            tls.require_client_certificate &&
            tls.client_ca.empty()
        ) {
            throw std::invalid_argument(
                "TLS client_ca is required when client certificates are mandatory"
            );
        }

        if (
            tls.alpn_protocols.empty()
        ) {
            throw std::invalid_argument(
                "TLS ALPN protocol list must not be empty"
            );
        }

        std::unordered_set<
            std::string
        > protocols;

        for (
            const auto& protocol :
            tls.alpn_protocols
        ) {
            if (
                protocol.empty() ||
                protocol.size() > 255
            ) {
                throw std::invalid_argument(
                    "TLS ALPN protocol names must contain 1-255 bytes"
                );
            }

            bool protocol_supported =
                protocol ==
                "http/1.1";

#ifdef GUNGNIR_WITH_HTTP2
            protocol_supported =
                protocol_supported ||
                (
                    options.http2 &&
                    protocol == "h2"
                );
#endif

            if (!protocol_supported) {
                throw std::invalid_argument(
                    "TLS ALPN protocol is not enabled by the configured HTTP transports"
                );
            }

            if (
                !protocols
                    .insert(protocol)
                    .second
            ) {
                throw std::invalid_argument(
                    "TLS ALPN protocol names must be unique"
                );
            }
        }

#ifndef GUNGNIR_WITH_TLS
        throw std::logic_error(
            "TLS runtime configuration requires a GUNGNIR_WITH_TLS build"
        );
#endif
    }
}


} // namespace gungnir::http::detail
