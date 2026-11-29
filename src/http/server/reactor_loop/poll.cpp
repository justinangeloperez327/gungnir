#include "../internal.hpp"

namespace gungnir::http::detail {

// One poll descriptor per connection, with the events its state needs.
auto Server::Impl::append_connection_descriptors(std::vector<PollFd>& descriptors) -> void {
        for (
            const auto& connection :
            connections
        ) {
            short events = 0;

#ifdef GUNGNIR_WITH_TLS
            if (
                connection.tls &&
                !connection
                    .tls_handshake_complete
            ) {
                if (
                    connection
                        .tls_want_write
                ) {
                    events |=
                        poll_write_event;
                }

                if (
                    connection
                        .tls_want_read ||
                    events == 0
                ) {
                    events |=
                        poll_read_event;
                }
            } else if (
                connection.tls &&
                connection
                    .tls_shutdown_pending
            ) {
                if (
                    connection
                        .tls_want_read
                ) {
                    events |=
                        poll_read_event;
                }

                if (
                    connection
                        .tls_want_write ||
                    events == 0
                ) {
                    events |=
                        poll_write_event;
                }
            } else if (
                connection.tls &&
                connection
                    .tls_handshake_complete &&
                (
                    connection
                        .tls_want_read ||
                    connection
                        .tls_want_write
                )
            ) {
                if (
                    connection
                        .tls_want_read
                ) {
                    events |=
                        poll_read_event;
                }

                if (
                    connection
                        .tls_want_write
                ) {
                    events |=
                        poll_write_event;
                }
            } else
#endif
#ifdef GUNGNIR_WITH_HTTP2
            if (connection.http2) {
                if (
                    !connection.output.empty()
                ) {
                    events |=
                        poll_write_event;
                }

                if (
                    connection.http2
                        ->want_read() &&
                    !connection
                        .http2_going_away
                ) {
                    events |=
                        poll_read_event;
                }

                if (
                    events == 0 &&
                    !connection
                        .http2_going_away
                ) {
                    events =
                        poll_read_event;
                }
            } else
#endif
            if (connection.websocket) {
                if (
                    connection
                        .pending_websocket
                ) {
                    events = 0;
                } else if (
                    connection
                        .output.empty()
                ) {
                    events =
                        poll_read_event;
                } else {
                    events =
                        poll_write_event;
                }
            } else if (
                connection.pending
            ) {
                events =
                    poll_read_event;
            } else if (
                connection.output.empty()
            ) {
                events =
                    poll_read_event;
            } else {
                events =
                    poll_write_event;
            }

            descriptors.push_back(
                PollFd{
                    connection.socket,
                    events,
                    0
                }
            );
        }
}

// Runs the read/write/TLS/HTTP2/WebSocket handlers of connections that
// poll reported ready.
auto Server::Impl::service_ready_connections(std::vector<PollFd>& descriptors, std::size_t offset, std::size_t count) -> void {
        for (
            std::size_t index = 0;
            index < count;
            ++index
        ) {
            auto& connection =
                connections[index];

            const auto events =
                descriptors[
                    index + offset
                ].revents;

            if (
                (
                    events &
                    (
                        POLLERR |
                        POLLHUP |
                        POLLNVAL
                    )
                ) != 0
            ) {
                close_connection(
                    connection
                );
                continue;
            }

#ifdef GUNGNIR_WITH_TLS
            if (
                connection.tls &&
                connection
                    .tls_shutdown_pending &&
                (
                    (
                        events &
                        poll_read_event
                    ) != 0 ||
                    (
                        events &
                        poll_write_event
                    ) != 0
                )
            ) {
                tls_shutdown_ready(
                    connection
                );

                continue;
            }

            if (
                connection.tls &&
                !connection
                    .tls_handshake_complete &&
                (
                    (
                        events &
                        poll_read_event
                    ) != 0 ||
                    (
                        events &
                        poll_write_event
                    ) != 0
                )
            ) {
                if (
                    !tls_handshake_ready(
                        connection
                    )
                ) {
                    continue;
                }

                read_ready(
                    connection
                );

                continue;
            }
#endif

            if (
                connection.output.empty() &&
                (
                    events &
                    poll_read_event
                ) != 0
            ) {
                read_ready(
                    connection
                );
            }

            if (
                !connection.closing &&
                !connection.output.empty() &&
                (
                    events &
                    poll_write_event
                ) != 0
            ) {
                write_ready(
                    connection
                );
            }

#ifdef GUNGNIR_WITH_TLS
            if (
                !connection.closing &&
                connection.tls &&
                connection
                    .tls_handshake_complete &&
                connection
                    .tls_want_write &&
                (
                    events &
                    poll_write_event
                ) != 0 &&
                connection.output.empty()
            ) {
                read_ready(
                    connection
                );
            }

            if (
                !connection.closing &&
                connection.tls &&
                connection
                    .tls_handshake_complete &&
                connection
                    .tls_want_read &&
                (
                    events &
                    poll_read_event
                ) != 0 &&
                !connection.output.empty()
            ) {
                write_ready(
                    connection
                );
            }
#endif
        }
}

} // namespace gungnir::http::detail
