#include "internal.hpp"

namespace gungnir::http::detail {

auto Server::Impl::request_stream_chunk(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.stream ||
        connection.pending_stream ||
        !connection.output.empty()
    ) {
        return;
    }

    try {
        auto pending =
            std::make_shared<
                PendingStreamChunk
            >(
                connection.stream
            );

        connection.pending_stream =
            pending;

        connection.phase_started =
            Clock::now();

        auto task =
            connection.stream->next(
                connection.stream_request
                    ? connection
                        .stream_request
                        ->token()
                    : CancellationToken{}
            );

        settle_stream_chunk(
            std::move(task),
            pending,
            wakeup,
            dispatches
        );
    } catch (...) {
        observability::
            global_meter()
            ->counter(
                "http.server.stream.failures"
            )
            .add(
                1.0,
                {
                    {
                        "reason",
                        "producer_start"
                    }
                }
            );

        close_connection(
            connection
        );
    }
}

auto Server::Impl::complete_ready_stream(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.pending_stream ||
        !connection
            .pending_stream
            ->ready.load(
                std::memory_order_acquire
            )
    ) {
        return;
    }

    auto pending =
        std::move(
            connection.pending_stream
        );

    if (pending->exception) {
        observability::
            global_meter()
            ->counter(
                "http.server.stream.failures"
            )
            .add(
                1.0,
                {
                    {
                        "reason",
                        "producer_exception"
                    }
                }
            );

        close_connection(
            connection
        );

        return;
    }

    if (!pending->chunk) {
        connection.stream.reset();

        connection.output =
            wire::
                serialize_chunk_end();

        connection.output_offset = 0;

        connection
            .stream_terminal_queued =
            true;

        connection.phase_started =
            Clock::now();

        return;
    }

    if (
        pending->chunk->empty()
    ) {
        request_stream_chunk(
            connection
        );

        return;
    }

    if (
        pending->chunk->size() >
        options
            .max_stream_chunk_bytes
    ) {
        observability::
            global_meter()
            ->counter(
                "http.server.stream.failures"
            )
            .add(
                1.0,
                {
                    {
                        "reason",
                        "chunk_too_large"
                    }
                }
            );

        close_connection(
            connection
        );

        return;
    }

    const auto chunk_size =
        pending->chunk->size();

    connection.output =
        wire::serialize_chunk(
            *pending->chunk
        );

    connection.output_offset = 0;
    connection.phase_started =
        Clock::now();

    auto meter =
        observability::
            global_meter();

    meter->counter(
        "http.server.stream.chunk.count"
    ).add();

    meter->counter(
        "http.server.stream.bytes"
    ).add(
        static_cast<double>(
            chunk_size
        )
    );
}

auto Server::Impl::complete_ready_handler(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.pending ||
        !connection.pending->ready.load(
            std::memory_order_acquire
        )
    ) {
        return;
    }

    auto pending =
        std::move(
            connection.pending
        );

    try {
        const auto failed =
            pending->exception ||
            !pending->response;

        auto response =
            failed
            ? error_response(
                500,
                "Internal Server Error"
              )
            : std::move(
                *pending->response
              );

        const auto keep_alive =
            !failed &&
            running.load() &&
            pending->keep_alive &&
            !connection.close_after_write;

        const auto directive =
            keep_alive
                ? ConnectionDirective::
                    keep_alive
                : ConnectionDirective::
                    close;

        if (
            !failed &&
            response.websocket_upgrade()
        ) {
            const auto handshake =
                websocket::wire::
                    handshake(
                        pending->request,
                        response
                            .websocket_protocol()
                    );

            if (!handshake) {
                observability::
                    global_meter()
                    ->counter(
                        "http.server.websocket.upgrade.count"
                    )
                    .add(
                        1.0,
                        {
                            {
                                "outcome",
                                "rejected"
                            }
                        }
                    );

                queue_error(
                    connection,
                    400,
                    "Invalid WebSocket upgrade"
                );

                return;
            }

            connection.output =
                websocket_upgrade_response(
                    *handshake
                );

            connection.websocket =
                response
                    .websocket_session();

            connection.websocket_request =
                pending;

            connection.output_offset = 0;
            connection.close_after_write =
                false;
            connection.phase_started =
                Clock::now();

            observability::
                global_meter()
                ->counter(
                    "http.server.websocket.upgrade.count"
                )
                .add(
                    1.0,
                    {
                        {
                            "outcome",
                            "accepted"
                        }
                    }
                );

            return;
        }

        if (
            !failed &&
            response.streaming()
        ) {
            connection.output =
                wire::
                    serialize_stream_headers(
                        response,
                        pending->omit_body,
                        directive
                    );

            if (!pending->omit_body) {
                connection.stream =
                    response.body_stream();

                connection.stream_request =
                    pending;
            }
        } else {
            connection.output =
                wire::serialize_response(
                    response,
                    pending->omit_body,
                    directive
                );
        }

        connection.output_offset = 0;
        connection.close_after_write =
            !keep_alive;
        connection.phase_started =
            Clock::now();
    } catch (...) {
        queue_error(
            connection,
            500,
            "Internal Server Error"
        );
    }
}

auto Server::Impl::complete_ready_handlers() noexcept -> void {
    for (
        auto& connection :
        connections
    ) {
        complete_ready_handler(
            connection
        );

        complete_ready_stream(
            connection
        );

        complete_ready_websocket(
            connection
        );

#ifdef GUNGNIR_WITH_HTTP2
        complete_ready_http2(
            connection
        );
#endif
    }
}

auto Server::Impl::prepare_response(
    ConnectionState& connection
) -> void {
    if (
        !connection.output.empty() ||
        connection.pending ||
        connection.stream ||
        connection.pending_stream ||
        connection.stream_terminal_queued ||
        connection.websocket ||
        connection.pending_websocket
#ifdef GUNGNIR_WITH_HTTP2
        || connection.http2
#endif
    ) {
        return;
    }

    const auto expected =
        request_size(
            connection.input,
            options
        );

    if (!expected) {
        return;
    }

    auto raw =
        connection.input.substr(
            0,
            *expected
        );

    connection.input.erase(
        0,
        *expected
    );

    CancellationSource cancellation;

    auto request =
        wire::parse_request(
            raw,
            cancellation.token(),
#ifdef GUNGNIR_WITH_TLS
            static_cast<bool>(
                connection.tls
            )
#else
            false
#endif
        );

    request.client_ip(
        connection.client_ip
    );

    ++connection.requests_served;

    if (
        dispatches->active() >=
        options.max_active_dispatches
    ) {
        connection.output =
            wire::serialize_response(
                overload_response(),
                request.method() ==
                    Method::head,
                ConnectionDirective::
                    close
            );

        connection.output_offset = 0;
        connection.close_after_write =
            true;
        connection.phase_started =
            Clock::now();
        connection.input.clear();

        record_overload();
        return;
    }

    auto pending =
        std::make_shared<
            PendingDispatch
        >(
            std::move(request),
            std::move(cancellation),
            view_engine
        );

    pending->keep_alive =
        running.load() &&
        keep_alive_for(
            raw,
            pending->request,
            options,
            connection.requests_served
        );

    pending->omit_body =
        pending->request.method() ==
        Method::head;

    connection.pending =
        pending;

    connection.phase_started =
        Clock::now();

    auto task =
        router.dispatch(
            pending->request
        );

    settle_dispatch(
        std::move(task),
        pending,
        wakeup,
        dispatches
    );

    complete_ready_handler(
        connection
    );
}

auto Server::Impl::queue_error(
    ConnectionState& connection,
    int status,
    std::string body
) noexcept -> void {
    try {
        connection.output =
            wire::serialize_response(
                error_response(
                    status,
                    std::move(body)
                ),
                false,
                ConnectionDirective::
                    close
            );

        if (connection.pending) {
            connection.pending->cancel();
        }

        if (
            connection.stream_request
        ) {
            connection
                .stream_request
                ->cancel();
        }

        connection.pending.reset();
        connection
            .pending_stream
            .reset();
        connection.stream.reset();
        connection
            .stream_request
            .reset();
        connection
            .stream_terminal_queued =
            false;

        if (
            connection
                .websocket_request
        ) {
            connection
                .websocket_request
                ->cancel();
        }

        connection
            .pending_websocket
            .reset();
        connection.websocket.reset();
        connection
            .websocket_request
            .reset();
        connection
            .websocket_fragment_opcode
            .reset();
        connection
            .websocket_fragment
            .clear();
        connection.output_offset = 0;
        connection.close_after_write =
            true;
        connection.phase_started =
            Clock::now();
        connection.input.clear();
    } catch (...) {
        close_connection(
            connection
        );
    }
}


namespace server_internal {

DetachedTask settle_dispatch(
    Task<Response> task,
    std::shared_ptr<PendingDispatch> pending,
    std::shared_ptr<WakeState> wakeup,
    std::shared_ptr<DispatchTracker> dispatches
) {
    dispatches->begin();

    auto scope =
        pending->span.valid()
            ? pending->span.scope()
            : observability::Scope{};

    auto view_scope =
        view::runtime::activate(
            pending->view_engine
        );

    int response_status = 500;
    std::string outcome{"error"};

    try {
        pending->response.emplace(
            co_await task
        );

        response_status =
            pending->response->status();

        pending->span.attribute(
            "http.response.status_code",
            std::to_string(
                response_status
            )
        );

        if (response_status >= 500) {
            pending->span.error(
                "HTTP server error response"
            );
        } else {
            pending->span.status(
                observability::
                    SpanStatus::ok
            );

            outcome = "ok";
        }
    } catch (
        const OperationCancelled&
    ) {
        response_status = 499;
        outcome = "cancelled";

        pending->span.attribute(
            "http.request.cancelled",
            "true"
        );

        pending->exception =
            std::current_exception();
    } catch (
        const std::exception& error
    ) {
        pending->span.error(
            error.what()
        );

        pending->exception =
            std::current_exception();
    } catch (...) {
        pending->span.error(
            "Unknown HTTP dispatch exception"
        );

        pending->exception =
            std::current_exception();
    }

    const auto elapsed =
        std::chrono::duration<
            double,
            std::milli
        >(
            Clock::now() -
            pending->metric_started
        ).count();

    auto metric_attributes =
        observability::Attributes{
            {
                "http.request.method",
                std::string{
                    to_string(
                        pending->request.method()
                    )
                }
            },
            {
                "url.path",
                std::string{
                    pending->request.path()
                }
            },
            {
                "http.response.status_code",
                std::to_string(
                    response_status
                )
            },
            {
                "outcome",
                outcome
            }
        };

    auto meter =
        observability::
            global_meter();

    meter->histogram(
        "http.server.request.duration"
    ).record(
        elapsed,
        metric_attributes
    );

    meter->counter(
        "http.server.request.count"
    ).add(
        1.0,
        std::move(
            metric_attributes
        )
    );

    pending->span.end();

    pending->ready.store(
        true,
        std::memory_order_release
    );

    wakeup->notify();
    dispatches->finish();
}

DetachedTask settle_stream_chunk(
    Task<BodyStream::Chunk> task,
    std::shared_ptr<
        PendingStreamChunk
    > pending,
    std::shared_ptr<WakeState> wakeup,
    std::shared_ptr<DispatchTracker>
        dispatches
) {
    dispatches->begin();

    try {
        pending->chunk =
            co_await task;
    } catch (...) {
        pending->exception =
            std::current_exception();
    }

    pending->ready.store(
        true,
        std::memory_order_release
    );

    wakeup->notify();
    dispatches->finish();
}

DetachedTask settle_websocket_message(
    Task<WebSocketSession::Reply> task,
    std::shared_ptr<
        PendingWebSocketMessage
    > pending,
    std::shared_ptr<WakeState> wakeup,
    std::shared_ptr<DispatchTracker>
        dispatches
) {
    dispatches->begin();

    try {
        pending->reply =
            co_await task;
    } catch (...) {
        pending->exception =
            std::current_exception();
    }

    pending->ready.store(
        true,
        std::memory_order_release
    );

    wakeup->notify();
    dispatches->finish();
}

void close_connection(
    ConnectionState& connection
) noexcept {
    if (connection.pending) {
        connection.pending->cancel();
    }

    if (connection.stream_request) {
        connection
            .stream_request
            ->cancel();
    }

    if (connection.websocket_request) {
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
            pending.pending->cancel();
        }
    }

    connection.pending_http2.clear();

    for (
        auto& stream :
        connection.http2_streams
    ) {
        if (stream.request) {
            stream.request->cancel();
        }
    }

    connection.http2_streams.clear();
    connection.http2.reset();
#endif

#ifdef GUNGNIR_WITH_TLS
    connection.tls.reset();
#endif

    close_socket(
        connection.socket
    );

    connection.socket =
        invalid_socket;

    connection.closing = true;
}


} // namespace server_internal

} // namespace gungnir::http::detail
