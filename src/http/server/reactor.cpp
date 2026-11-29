#include "internal.hpp"

namespace gungnir::http::detail {

auto Server::Impl::accept_ready() -> void {
    while (
        running.load() &&
        connections.size() <
            options.max_connections
    ) {
        const auto listening =
            listener.load();

        if (
            listening ==
            invalid_socket
        ) {
            return;
        }

        sockaddr_storage peer_address{};

#ifdef _WIN32
        int peer_length =
            static_cast<int>(
                sizeof(peer_address)
            );
#else
        socklen_t peer_length =
            static_cast<socklen_t>(
                sizeof(peer_address)
            );
#endif

        const auto client =
            ::accept(
                listening,
                reinterpret_cast<
                    sockaddr*
                >(&peer_address),
                &peer_length
            );

        if (
            client ==
            invalid_socket
        ) {
            const auto error =
                socket_error();

            if (
                interrupted(error)
            ) {
                continue;
            }

            if (
                would_block(error)
            ) {
                return;
            }

            if (!running.load()) {
                return;
            }

            throw std::runtime_error(
                "HTTP accept failed"
            );
        }

        if (
            !set_non_blocking(
                client
            )
        ) {
            close_socket(client);
            continue;
        }

        const auto now =
            Clock::now();

        ConnectionState connection;
        connection.socket = client;
        connection.client_ip =
            socket_ip(
                peer_address
            );

#ifdef GUNGNIR_WITH_TLS
        if (
            !attach_tls(
                connection
            )
        ) {
            close_socket(client);
            continue;
        }
#endif

        connection.input.reserve(
            std::min<std::size_t>(
                options.max_request_bytes,
                8192
            )
        );
        connection.phase_started =
            now;
        connection.last_activity =
            now;

        connections.push_back(
            std::move(connection)
        );

        publish_connection_gauge();
    }
}

auto Server::Impl::read_ready(
    ConnectionState& connection
) noexcept -> void {
#ifdef GUNGNIR_WITH_HTTP2
    if (connection.http2) {
        http2_read_ready(
            connection
        );

        return;
    }
#endif

    if (connection.websocket) {
        websocket_read_ready(
            connection
        );

        return;
    }

    try {
        char buffer[8192];

        while (true) {
            const auto received =
                receive_bytes(
                    connection,
                    buffer,
                    sizeof(buffer)
                );

            if (
                received.state ==
                IoState::progress
            ) {
                const auto new_request =
                    connection.input.empty();

                connection.input.append(
                    buffer,
                    received.count
                );

                const auto activity =
                    Clock::now();

                if (new_request) {
                    connection.phase_started =
                        activity;
                }

                connection.last_activity =
                    activity;

                if (
                    request_size(
                        connection.input,
                        options
                    )
                ) {
                    break;
                }

                continue;
            }

            if (
                received.state ==
                IoState::would_block
            ) {
                break;
            }

            close_connection(
                connection
            );

            return;
        }

        prepare_response(
            connection
        );
    } catch (
        const HeaderLimitError&
    ) {
        queue_error(
            connection,
            431,
            "Request Header Fields Too Large"
        );
    } catch (
        const std::length_error&
    ) {
        queue_error(
            connection,
            413,
            "Payload Too Large"
        );
    } catch (
        const std::invalid_argument&
    ) {
        queue_error(
            connection,
            400,
            "Bad Request"
        );
    } catch (...) {
        queue_error(
            connection,
            500,
            "Internal Server Error"
        );
    }
}

auto Server::Impl::write_ready(
    ConnectionState& connection
) noexcept -> void {
    try {
        while (
            connection.output_offset <
            connection.output.size()
        ) {
            const auto remaining =
                connection.output.size() -
                connection.output_offset;

            const auto written =
                send_bytes(
                    connection,
                    connection.output.data() +
                        connection.output_offset,
                    remaining
                );

            if (
                written.state ==
                IoState::progress
            ) {
                connection.output_offset +=
                    written.count;

                connection.last_activity =
                    Clock::now();

                continue;
            }

            if (
                written.state ==
                IoState::would_block
            ) {
                return;
            }

            close_connection(
                connection
            );

            return;
        }

        const auto close =
            connection.close_after_write;

        const auto stream_continues =
            static_cast<bool>(
                connection.stream
            ) ||
            static_cast<bool>(
                connection.pending_stream
            );

        const auto stream_terminal =
            connection
                .stream_terminal_queued;

        connection.output.clear();
        connection.output_offset = 0;
        connection.phase_started =
            Clock::now();

#ifdef GUNGNIR_WITH_HTTP2
        if (connection.http2) {
            connection.close_after_write =
                false;

            flush_http2_output(
                connection
            );

            if (
                !connection.output.empty()
            ) {
                return;
            }

            if (
                connection
                    .http2_going_away &&
                connection.pending_http2
                    .empty() &&
                connection.http2
                    ->active_streams() ==
                    0
            ) {
                graceful_close(
                    connection
                );
            }

            return;
        }
#endif

        if (connection.websocket) {
            connection.close_after_write =
                false;

            if (close) {
                graceful_close(
                    connection
                );

                return;
            }

            process_websocket_buffer(
                connection
            );

            return;
        }

        if (stream_continues) {
            request_stream_chunk(
                connection
            );

            return;
        }

        if (stream_terminal) {
            connection
                .stream_terminal_queued =
                false;

            connection
                .stream_request
                .reset();
        }

        connection.close_after_write =
            false;

        if (close) {
            graceful_close(
                connection
            );

            return;
        }

        if (
            !connection.input.empty()
        ) {
            prepare_response(
                connection
            );
        }
    } catch (...) {
        close_connection(
            connection
        );
    }
}

} // namespace gungnir::http::detail
