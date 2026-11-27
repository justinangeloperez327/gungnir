#include "internal.hpp"

namespace gungnir::http::detail {

auto Server::Impl::reactor_loop() -> void {
    std::optional<
        Clock::time_point
    > drain_deadline;

    while (true) {
        ::gungnir::detail::
            dispatch_due_timers();

        complete_ready_handlers();

        const auto now =
            Clock::now();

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

        remove_closed();

        if (
            !running.load() &&
            connections.empty()
        ) {
            return;
        }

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
            return;
        }

        expire_connections(now);
        remove_closed();

        std::vector<PollFd> descriptors;
        descriptors.reserve(
            connections.size() + 2
        );

        descriptors.push_back(
            PollFd{
                wakeup->reader(),
                poll_read_event,
                0
            }
        );

        const auto active_listener =
            listener.load();

        const bool poll_listener =
            running.load() &&
            active_listener !=
                invalid_socket &&
            connections.size() <
                options.max_connections;

        if (poll_listener) {
            descriptors.push_back(
                PollFd{
                    active_listener,
                    poll_read_event,
                    0
                }
            );
        }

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

        if (
            descriptors.empty()
        ) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds{
                    reactor_poll_timeout_ms
                }
            );
            continue;
        }

        const auto timer_timeout =
            ::gungnir::detail::
                timer_poll_timeout(
                    std::chrono::milliseconds{
                        reactor_poll_timeout_ms
                    }
                );

        const auto status =
            poll_sockets(
                descriptors.data(),
                descriptors.size(),
                static_cast<int>(
                    timer_timeout.count()
                )
            );

        if (status < 0) {
            const auto error =
                socket_error();

            if (
                interrupted(error)
            ) {
                continue;
            }

            if (!running.load()) {
                continue;
            }

            throw std::runtime_error(
                "HTTP socket readiness polling failed"
            );
        }

        if (status == 0) {
            continue;
        }

        if (
            (
                descriptors.front()
                    .revents &
                poll_read_event
            ) != 0
        ) {
            wakeup->drain();

            ::gungnir::detail::
                dispatch_due_timers();

            complete_ready_handlers();
        }

        std::size_t offset = 1;

        if (poll_listener) {
            const auto events =
                descriptors[offset]
                    .revents;

            if (
                (
                    events &
                    poll_read_event
                ) != 0
            ) {
                accept_ready();
            }

            ++offset;
        }

        const auto count =
            std::min(
                connections.size(),
                descriptors.size() -
                    offset
            );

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

        remove_closed();
    }
}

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
