#include "../internal.hpp"

namespace gungnir::http::detail {

// When the server stops accepting: close the listener, answer idle
// connections and start the graceful drain window.
auto Server::Impl::begin_drain(std::optional<Clock::time_point>& drain_deadline, Clock::time_point now) -> void {
        if (
            !running.load() &&
            !drain_deadline
        ) {
            const auto socket =
                listener.exchange(
                    invalid_socket
                );

            close_socket(socket);

            drain_deadline =
                now +
                options.shutdown_timeout;

            for (
                auto& connection :
                connections
            ) {
#ifdef GUNGNIR_WITH_HTTP2
                if (connection.http2) {
                    try {
                        if (
                            !connection
                                .http2_going_away
                        ) {
                            connection.http2
                                ->graceful_shutdown();

                            connection
                                .http2_going_away =
                                true;
                        }

                        flush_http2_output(
                            connection
                        );

                        if (
                            connection
                                .pending_http2
                                .empty() &&
                            connection.http2
                                ->active_streams() ==
                                0 &&
                            connection.output.empty()
                        ) {
                            graceful_close(
                                connection
                            );
                        }
                    } catch (...) {
                        close_connection(
                            connection
                        );
                    }

                    continue;
                }
#endif

                if (connection.websocket) {
                    if (
                        connection
                            .websocket_request
                    ) {
                        connection
                            .websocket_request
                            ->cancel();
                    }

                    connection.input.clear();

                    if (
                        connection.output.empty() &&
                        !connection
                            .websocket_close_sent
                    ) {
                        try {
                            connection.output =
                                websocket::wire::
                                    serialize_server_frame(
                                        WebSocketOpcode::close,
                                        websocket_close_payload(
                                            1001,
                                            "Server shutdown"
                                        )
                                    );

                            connection.output_offset = 0;
                            connection
                                .websocket_close_sent =
                                true;
                        } catch (...) {
                            close_connection(
                                connection
                            );

                            continue;
                        }
                    }

                    connection.close_after_write =
                        true;

                    continue;
                }

                const auto has_in_flight_work =
                    connection.pending ||
                    connection.pending_stream ||
                    !connection.output.empty();

                if (!has_in_flight_work) {
                    close_connection(
                        connection
                    );
                    continue;
                }

                connection.input.clear();
                connection.close_after_write =
                    true;
            }
        }
}

// Once the drain window has passed, close every remaining connection.
auto Server::Impl::expire_drain(const std::optional<Clock::time_point>& drain_deadline, Clock::time_point now) -> bool {
        if (
            drain_deadline &&
            now >= *drain_deadline
        ) {
            for (
                auto& connection :
                connections
            ) {
                if (connection.pending) {
                    connection.pending->cancel();
                }

                if (
                    connection
                        .stream_request
                ) {
                    connection
                        .stream_request
                        ->cancel();
                }

                if (
                    connection
                        .websocket_request
                ) {
                    connection
                        .websocket_request
                        ->cancel();
                }

#ifdef GUNGNIR_WITH_HTTP2
                for (
                    auto& pending :
                    connection.pending_http2
                ) {
                    if (pending.pending) {
                        pending.pending
                            ->cancel();
                    }
                }
#endif
            }

            close_all();
            return true;
        }
    return false;
}

} // namespace gungnir::http::detail
