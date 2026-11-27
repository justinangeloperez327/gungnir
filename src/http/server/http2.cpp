#include "internal.hpp"

namespace gungnir::http::detail {

#if defined(GUNGNIR_WITH_HTTP2)

auto Server::Impl::flush_http2_output(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.http2 ||
        !connection.output.empty()
    ) {
        return;
    }

    try {
        connection.output =
            connection.http2
                ->next_output();

        connection.output_offset = 0;

        if (!connection.output.empty()) {
            connection.phase_started =
                Clock::now();
        }
    } catch (...) {
        close_connection(
            connection
        );
    }
}

auto Server::Impl::dispatch_http2_requests(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.http2
    ) {
        return;
    }

    try {
        for (
            const auto stream_id :
            connection.http2
                ->take_closed_streams()
        ) {
            auto& pending =
                connection.pending_http2;

            const auto found =
                std::find_if(
                    pending.begin(),
                    pending.end(),
                    [stream_id](
                        const auto& item
                    ) {
                        return
                            item.stream_id ==
                            stream_id;
                    }
                );

            if (
                found !=
                pending.end()
            ) {
                if (found->pending) {
                    found->pending
                        ->cancel();
                }

                pending.erase(found);
            }
        }

        if (
            connection
                .http2_going_away
        ) {
            flush_http2_output(
                connection
            );

            return;
        }

        auto requests =
            connection.http2
                ->take_requests();

        for (
            auto& request_data :
            requests
        ) {
            if (
                dispatches->active() >=
                options.max_active_dispatches
            ) {
                connection.http2
                    ->submit_response(
                        request_data.stream_id,
                        overload_response(),
                        request_data.method ==
                            Method::head
                    );

                record_overload();
                continue;
            }

            if (
                connection.pending_http2
                    .size() >=
                options.http2
                    ->max_concurrent_streams
            ) {
                connection.http2
                    ->reset_stream(
                        request_data
                            .stream_id,
                        NGHTTP2_REFUSED_STREAM
                    );

                continue;
            }

            CancellationSource
                cancellation;

            Request request{
                request_data.method,
                std::move(
                    request_data.path
                ),
                std::move(
                    request_data.body
                ),
                cancellation.token(),
                true
            };

            request.client_ip(
                connection.client_ip
            );

            for (
                auto& [name, value] :
                request_data.headers
            ) {
                request.set_header(
                    std::move(name),
                    std::move(value)
                );
            }

            auto pending =
                std::make_shared<
                    PendingDispatch
                >(
                    std::move(request),
                    std::move(
                        cancellation
                    ),
                    view_engine
                );

            pending->keep_alive = true;

            pending->omit_body =
                pending->request.method() ==
                Method::head;

            auto task =
                router.dispatch(
                    pending->request
                );

            connection
                .pending_http2
                .push_back({
                    request_data.stream_id,
                    pending
                });

            settle_dispatch(
                std::move(task),
                pending,
                wakeup,
                dispatches
            );
        }

        flush_http2_output(
            connection
        );
    } catch (...) {
        try {
            connection.http2
                ->terminate(
                    NGHTTP2_INTERNAL_ERROR
                );

            connection
                .http2_going_away =
                true;

            flush_http2_output(
                connection
            );
        } catch (...) {
            close_connection(
                connection
            );
        }
    }
}

auto Server::Impl::request_http2_stream_chunk(
    ConnectionState& connection,
    PendingHttp2Stream& stream
) noexcept -> void {
    if (
        connection.closing ||
        !connection.http2 ||
        !stream.stream ||
        stream.pending ||
        stream.finished ||
        stream.waiting_for_drain ||
        !connection.output.empty()
    ) {
        return;
    }

    try {
        auto pending =
            std::make_shared<
                PendingStreamChunk
            >(stream.stream);

        stream.pending =
            pending;

        connection.phase_started =
            Clock::now();

        auto task =
            stream.stream->next(
                stream.request
                    ? stream.request->token()
                    : CancellationToken{}
            );

        settle_stream_chunk(
            std::move(task),
            pending,
            wakeup,
            dispatches
        );
    } catch (...) {
        try {
            connection.http2
                ->reset_stream(
                    stream.stream_id,
                    NGHTTP2_INTERNAL_ERROR
                );
        } catch (...) {
        }

        stream.finished = true;

        if (stream.request) {
            stream.request->cancel();
        }
    }
}

auto Server::Impl::complete_ready_http2_streams(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.http2
    ) {
        return;
    }

    for (
        auto& stream :
        connection.http2_streams
    ) {
        if (
            stream.waiting_for_drain &&
            connection.output.empty()
        ) {
            stream.waiting_for_drain =
                false;
        }

        if (
            stream.pending &&
            stream.pending
                ->ready.load(
                    std::memory_order_acquire
                )
        ) {
            auto pending =
                std::move(
                    stream.pending
                );

            if (pending->exception) {
                try {
                    connection.http2
                        ->reset_stream(
                            stream.stream_id,
                            NGHTTP2_INTERNAL_ERROR
                        );
                } catch (...) {
                }

                stream.finished = true;

                if (stream.request) {
                    stream.request->cancel();
                }

                continue;
            }

            if (!pending->chunk) {
                try {
                    connection.http2
                        ->finish_stream(
                            stream.stream_id
                        );

                    flush_http2_output(
                        connection
                    );
                } catch (...) {
                    try {
                        connection.http2
                            ->reset_stream(
                                stream.stream_id,
                                NGHTTP2_INTERNAL_ERROR
                            );
                    } catch (...) {
                    }
                }

                stream.stream.reset();
                stream.finished = true;
                continue;
            }

            if (
                pending->chunk->empty()
            ) {
                request_http2_stream_chunk(
                    connection,
                    stream
                );

                continue;
            }

            if (
                pending->chunk->size() >
                options
                    .max_stream_chunk_bytes
            ) {
                try {
                    connection.http2
                        ->reset_stream(
                            stream.stream_id,
                            NGHTTP2_INTERNAL_ERROR
                        );
                } catch (...) {
                }

                stream.finished = true;

                if (stream.request) {
                    stream.request->cancel();
                }

                continue;
            }

            try {
                const auto bytes =
                    pending->chunk->size();

                connection.http2
                    ->push_stream_chunk(
                        stream.stream_id,
                        std::move(
                            *pending->chunk
                        )
                    );

                flush_http2_output(
                    connection
                );

                stream.waiting_for_drain =
                    !connection.output.empty();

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
                        bytes
                    )
                );
            } catch (...) {
                stream.finished = true;

                if (stream.request) {
                    stream.request->cancel();
                }
            }
        }

        request_http2_stream_chunk(
            connection,
            stream
        );
    }
}

auto Server::Impl::complete_ready_http2(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.http2
    ) {
        return;
    }

    try {
        for (
            const auto stream_id :
            connection.http2
                ->take_closed_streams()
        ) {
            auto& items =
                connection.pending_http2;

            const auto found =
                std::find_if(
                    items.begin(),
                    items.end(),
                    [stream_id](
                        const auto& item
                    ) {
                        return
                            item.stream_id ==
                            stream_id;
                    }
                );

            if (
                found != items.end()
            ) {
                if (found->pending) {
                    found->pending
                        ->cancel();
                }

                items.erase(found);
            }

            auto& streams =
                connection.http2_streams;

            const auto stream_found =
                std::find_if(
                    streams.begin(),
                    streams.end(),
                    [stream_id](
                        const auto& item
                    ) {
                        return
                            item.stream_id ==
                            stream_id;
                    }
                );

            if (
                stream_found !=
                streams.end()
            ) {
                if (
                    stream_found->request
                ) {
                    stream_found
                        ->request
                        ->cancel();
                }

                streams.erase(
                    stream_found
                );
            }
        }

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
                !iterator
                    ->pending
                    ->ready.load(
                        std::memory_order_acquire
                    )
            ) {
                ++iterator;
                continue;
            }

            auto dispatch =
                std::move(
                    iterator->pending
                );

            const auto failed =
                dispatch->exception ||
                !dispatch->response;

            auto response =
                failed
                ? error_response(
                    500,
                    "Internal Server Error"
                  )
                : std::move(
                    *dispatch->response
                  );

            if (
                response.streaming()
            ) {
                connection.http2
                    ->submit_stream_response(
                        iterator->stream_id,
                        response,
                        dispatch->omit_body
                    );

                if (
                    !dispatch->omit_body
                ) {
                    connection
                        .http2_streams
                        .push_back({
                            iterator
                                ->stream_id,
                            dispatch,
                            response
                                .body_stream(),
                            nullptr,
                            false,
                            false
                        });

                    request_http2_stream_chunk(
                        connection,
                        connection
                            .http2_streams
                            .back()
                    );
                }
            } else {
                connection.http2
                    ->submit_response(
                        iterator->stream_id,
                        response,
                        dispatch->omit_body
                    );
            }

            iterator =
                pending.erase(
                    iterator
                );
        }

        complete_ready_http2_streams(
            connection
        );

        flush_http2_output(
            connection
        );

        if (
            connection
                .http2_going_away &&
            connection.pending_http2
                .empty() &&
            connection.http2_streams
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
}

auto Server::Impl::http2_read_ready(
    ConnectionState& connection
) noexcept -> void {
    if (
        connection.closing ||
        !connection.http2
    ) {
        return;
    }

    try {
        char buffer[16384];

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
                connection.http2
                    ->receive(
                        std::string_view{
                            buffer,
                            received.count
                        }
                    );

                connection.last_activity =
                    Clock::now();

                dispatch_http2_requests(
                    connection
                );

                flush_http2_output(
                    connection
                );

                if (
                    !connection.output.empty()
                ) {
                    return;
                }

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
        try {
            connection.http2
                ->terminate(
                    NGHTTP2_PROTOCOL_ERROR
                );

            connection
                .http2_going_away =
                true;

            flush_http2_output(
                connection
            );
        } catch (...) {
            close_connection(
                connection
            );
        }
    }
}

#endif

} // namespace gungnir::http::detail
