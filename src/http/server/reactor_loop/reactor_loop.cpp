#include "../internal.hpp"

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

    begin_drain(drain_deadline, now);

        remove_closed();

        if (
            !running.load() &&
            connections.empty()
        ) {
            return;
        }

    if (expire_drain(drain_deadline, now)) return;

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

    append_connection_descriptors(descriptors);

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

    service_ready_connections(descriptors, offset, count);

        remove_closed();
    }
}

} // namespace gungnir::http::detail
