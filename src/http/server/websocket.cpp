#include "internal.hpp"

namespace gungnir::http::detail {

auto Server::Impl::websocket_upgrade_response(
    const WebSocketHandshake& handshake
) -> std::string {
    std::string response =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "upgrade: websocket\r\n"
        "connection: Upgrade\r\n"
        "sec-websocket-accept: ";

    response += handshake.accept;
    response += "\r\n";

    if (!handshake.protocol.empty()) {
        response +=
            "sec-websocket-protocol: ";

        response +=
            handshake.protocol;

        response += "\r\n";
    }

    response += "\r\n";

    return response;
}

auto Server::Impl::websocket_close_payload(
    std::uint16_t code,
    std::string_view reason) -> std::string {
    if (
        !websocket::wire::
            valid_close_code(code)
    ) {
        throw std::invalid_argument(
            "Invalid WebSocket close code"
        );
    }

    if (
        reason.size() > 123 ||
        !websocket::wire::
            valid_utf8(reason)
    ) {
        throw std::invalid_argument(
            "Invalid WebSocket close reason"
        );
    }

    std::string payload;
    payload.reserve(
        reason.size() + 2
    );

    payload.push_back(
        static_cast<char>(
            (code >> 8) &
            0xff
        )
    );

    payload.push_back(
        static_cast<char>(
            code &
            0xff
        )
    );

    payload.append(
        reason.data(),
        reason.size()
    );

    return payload;
}

auto Server::Impl::websocket_fail(
    ConnectionState& connection,
    std::uint16_t code,
    std::string_view reason
) noexcept -> void {
    if (
        connection.closing ||
        connection.websocket_close_sent
    ) {
        close_connection(
            connection
        );

        return;
    }

    try {
        if (connection.websocket_request) {
            connection
                .websocket_request
                ->cancel();
        }

        connection.pending_websocket.reset();
        connection.websocket_fragment.clear();
        connection
            .websocket_fragment_opcode
            .reset();
        connection.input.clear();

        connection.output =
            websocket::wire::
                serialize_server_frame(
                    WebSocketOpcode::close,
                    websocket_close_payload(
                        code,
                        reason
                    )
                );

        connection.output_offset = 0;
        connection.close_after_write =
            true;
        connection.websocket_close_sent =
            true;
        connection.phase_started =
            Clock::now();

        observability::
            global_meter()
            ->counter(
                "http.server.websocket.failures"
            )
            .add(
                1.0,
                {
                    {
                        "close.code",
                        std::to_string(code)
                    }
                }
            );
    } catch (...) {
        close_connection(
            connection
        );
    }
}

auto Server::Impl::dispatch_websocket_message(
    ConnectionState& connection,
    WebSocketMessage message
) noexcept -> void {
    if (
        connection.closing ||
        !connection.websocket ||
        connection.pending_websocket ||
        !connection.output.empty()
    ) {
        return;
    }

    if (
        message.payload.size() >
        options
            .max_websocket_message_bytes
    ) {
        websocket_fail(
            connection,
            1009,
            "Message too large"
        );

        return;
    }

    if (
        message.opcode ==
            WebSocketOpcode::text &&
        !websocket::wire::
            valid_utf8(
                message.payload
            )
    ) {
        websocket_fail(
            connection,
            1007,
            "Invalid UTF-8"
        );

        return;
    }

    try {
        const auto payload_size =
            message.payload.size();

        auto pending =
            std::make_shared<
                PendingWebSocketMessage
            >(
                connection.websocket
            );

        auto task =
            connection.websocket
                ->receive(
                    std::move(message),
                    connection
                        .websocket_request
                        ? connection
                            .websocket_request
                            ->token()
                        : CancellationToken{}
                );

        connection.pending_websocket =
            pending;

        connection.phase_started =
            Clock::now();

        auto meter =
            observability::
                global_meter();

        meter->counter(
            "http.server.websocket.message.count"
        ).add(
            1.0,
            {
                {
                    "direction",
                    "received"
                }
            }
        );

        meter->counter(
            "http.server.websocket.bytes"
        ).add(
            static_cast<double>(
                payload_size
            ),
            {
                {
                    "direction",
                    "received"
                }
            }
        );

        settle_websocket_message(
            std::move(task),
            pending,
            wakeup,
            dispatches
        );
    } catch (...) {
        websocket_fail(
            connection,
            1011,
            "Message handler failed"
        );
    }
}

auto Server::Impl::process_websocket_buffer(
    ConnectionState& connection
) noexcept -> void {
    while (
        !connection.closing &&
        connection.websocket &&
        !connection.pending_websocket &&
        connection.output.empty()
    ) {
        try {
            auto parsed =
                websocket::wire::
                    parse_client_frame(
                        connection.input,
                        options
                            .max_websocket_message_bytes
                    );

            if (!parsed.frame) {
                if (
                    connection.input.size() >
                    options
                        .max_websocket_message_bytes +
                    14
                ) {
                    websocket_fail(
                        connection,
                        1009,
                        "Message too large"
                    );
                }

                return;
            }

            auto frame =
                std::move(
                    *parsed.frame
                );

            connection.input.erase(
                0,
                parsed.consumed
            );

            switch (frame.opcode) {
                case WebSocketOpcode::ping:
                    connection.output =
                        websocket::wire::
                            serialize_server_frame(
                                WebSocketOpcode::pong,
                                frame.payload
                            );

                    connection.output_offset = 0;
                    connection.phase_started =
                        Clock::now();

                    return;

                case WebSocketOpcode::pong:
                    continue;

                case WebSocketOpcode::close: {
                    if (
                        frame.payload.size() ==
                        1
                    ) {
                        websocket_fail(
                            connection,
                            1002,
                            "Invalid close payload"
                        );

                        return;
                    }

                    if (
                        frame.payload.size() >=
                        2
                    ) {
                        const auto code =
                            static_cast<
                                std::uint16_t
                            >(
                                (
                                    static_cast<
                                        std::uint8_t
                                    >(
                                        frame.payload[0]
                                    ) << 8
                                ) |
                                static_cast<
                                    std::uint8_t
                                >(
                                    frame.payload[1]
                                )
                            );

                        const std::string_view
                            reason{
                                frame.payload
                                    .data() + 2,
                                frame.payload
                                    .size() - 2
                            };

                        if (
                            !websocket::wire::
                                valid_close_code(
                                    code
                                ) ||
                            !websocket::wire::
                                valid_utf8(
                                    reason
                                )
                        ) {
                            websocket_fail(
                                connection,
                                1002,
                                "Invalid close frame"
                            );

                            return;
                        }
                    }

                    connection
                        .websocket_close_received =
                        true;

                    connection.output =
                        websocket::wire::
                            serialize_server_frame(
                                WebSocketOpcode::close,
                                frame.payload.empty()
                                    ? websocket_close_payload(
                                        1000
                                      )
                                    : frame.payload
                            );

                    connection.output_offset = 0;
                    connection.close_after_write =
                        true;
                    connection
                        .websocket_close_sent =
                        true;
                    connection.phase_started =
                        Clock::now();

                    if (
                        connection
                            .websocket_request
                    ) {
                        connection
                            .websocket_request
                            ->cancel();
                    }

                    return;
                }

                case WebSocketOpcode::
                    continuation: {
                    if (
                        !connection
                            .websocket_fragment_opcode
                    ) {
                        websocket_fail(
                            connection,
                            1002,
                            "Unexpected continuation"
                        );

                        return;
                    }

                    if (
                        frame.payload.size() >
                        options
                            .max_websocket_message_bytes -
                        std::min(
                            connection
                                .websocket_fragment
                                .size(),
                            options
                                .max_websocket_message_bytes
                        )
                    ) {
                        websocket_fail(
                            connection,
                            1009,
                            "Message too large"
                        );

                        return;
                    }

                    connection
                        .websocket_fragment +=
                        frame.payload;

                    if (!frame.final) {
                        continue;
                    }

                    WebSocketMessage message{
                        *connection
                            .websocket_fragment_opcode,
                        std::move(
                            connection
                                .websocket_fragment
                        )
                    };

                    connection
                        .websocket_fragment =
                        {};

                    connection
                        .websocket_fragment_opcode
                        .reset();

                    dispatch_websocket_message(
                        connection,
                        std::move(message)
                    );

                    return;
                }

                case WebSocketOpcode::text:
                case WebSocketOpcode::binary:
                    if (
                        connection
                            .websocket_fragment_opcode
                    ) {
                        websocket_fail(
                            connection,
                            1002,
                            "New data frame before fragmented message completed"
                        );

                        return;
                    }

                    if (frame.final) {
                        dispatch_websocket_message(
                            connection,
                            {
                                frame.opcode,
                                std::move(
                                    frame.payload
                                )
                            }
                        );

                        return;
                    }

                    connection
                        .websocket_fragment_opcode =
                        frame.opcode;

                    connection
                        .websocket_fragment =
                        std::move(
                            frame.payload
                        );

                    continue;

                default:
                    websocket_fail(
                        connection,
                        1002,
                        "Unsupported frame"
                    );

                    return;
            }
        } catch (
            const std::length_error&
        ) {
            websocket_fail(
                connection,
                1009,
                "Message too large"
            );

            return;
        } catch (
            const std::invalid_argument&
        ) {
            websocket_fail(
                connection,
                1002,
                "Protocol error"
            );

            return;
        } catch (...) {
            websocket_fail(
                connection,
                1011,
                "WebSocket processing error"
            );

            return;
        }
    }
}

auto Server::Impl::websocket_read_ready(
    ConnectionState& connection
) noexcept -> void {
    try {
        char buffer[8192];

        while (
            !connection.closing &&
            !connection.pending_websocket &&
            connection.output.empty()
        ) {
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
                connection.input.append(
                    buffer,
                    received.count
                );

                connection.last_activity =
                    Clock::now();

                process_websocket_buffer(
                    connection
                );

                continue;
            }

            if (
                received.state ==
                IoState::would_block
            ) {
                return;
            }

            close_connection(
                connection
            );

            return;
        }
    } catch (...) {
        websocket_fail(
            connection,
            1011,
            "WebSocket read failure"
        );
    }
}

auto Server::Impl::complete_ready_websocket(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.pending_websocket ||
        !connection
            .pending_websocket
            ->ready.load(
                std::memory_order_acquire
            )
    ) {
        return;
    }

    auto pending =
        std::move(
            connection.pending_websocket
        );

    if (pending->exception) {
        websocket_fail(
            connection,
            1011,
            "Message handler failed"
        );

        return;
    }

    if (!pending->reply) {
        process_websocket_buffer(
            connection
        );

        return;
    }

    auto reply =
        std::move(
            *pending->reply
        );

    if (
        reply.payload.size() >
        options
            .max_websocket_message_bytes
    ) {
        websocket_fail(
            connection,
            1009,
            "Reply too large"
        );

        return;
    }

    if (
        reply.opcode ==
            WebSocketOpcode::
                continuation
    ) {
        websocket_fail(
            connection,
            1011,
            "Invalid application reply opcode"
        );

        return;
    }

    if (
        reply.opcode ==
            WebSocketOpcode::text &&
        !websocket::wire::
            valid_utf8(
                reply.payload
            )
    ) {
        websocket_fail(
            connection,
            1011,
            "Application returned invalid UTF-8"
        );

        return;
    }

    try {
        const auto payload_size =
            reply.payload.size();

        connection.output =
            websocket::wire::
                serialize_server_frame(
                    reply.opcode,
                    reply.payload
                );

        connection.output_offset = 0;
        connection.phase_started =
            Clock::now();

        if (
            reply.opcode ==
            WebSocketOpcode::close
        ) {
            connection
                .websocket_close_sent =
                true;

            connection.close_after_write =
                true;
        }

        auto meter =
            observability::
                global_meter();

        meter->counter(
            "http.server.websocket.message.count"
        ).add(
            1.0,
            {
                {
                    "direction",
                    "sent"
                }
            }
        );

        meter->counter(
            "http.server.websocket.bytes"
        ).add(
            static_cast<double>(
                payload_size
            ),
            {
                {
                    "direction",
                    "sent"
                }
            }
        );
    } catch (...) {
        websocket_fail(
            connection,
            1011,
            "Unable to serialize WebSocket reply"
        );
    }
}


} // namespace gungnir::http::detail
