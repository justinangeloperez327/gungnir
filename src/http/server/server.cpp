#include "internal.hpp"

namespace gungnir::http::detail {

Server::Server(
    routing::Router& router,
    RuntimeOptions options
)
    : impl_(
        std::make_unique<Impl>(
            router,
            std::move(options)
        )
      ) {}

Server::~Server() = default;

void Server::listen(
    std::string host,
    std::uint16_t port
) {
    impl_->listen(
        std::move(host),
        port,
        CancellationToken{}
    );
}

void Server::listen(
    std::string host,
    std::uint16_t port,
    CancellationToken cancellation
) {
    impl_->listen(
        std::move(host),
        port,
        std::move(cancellation)
    );
}

void Server::stop() noexcept {
    impl_->stop();
}

void Server::configure(
    RuntimeOptions options
) {
    impl_->configure(
        std::move(options)
    );
}

void Server::view_engine(
    std::shared_ptr<view::Engine> engine
) {
    impl_->set_view_engine(
        std::move(engine)
    );
}

bool Server::running()
    const noexcept {
    return impl_->active.load(
        std::memory_order_acquire
    );
}

bool Server::accepting()
    const noexcept {
    return impl_->running.load(
        std::memory_order_acquire
    );
}

std::size_t Server::active_dispatches()
    const noexcept {
    return impl_->dispatches->active();
}

std::uint16_t Server::bound_port()
    const noexcept {
    return impl_->bound.load();
}

const RuntimeOptions&
Server::options() const noexcept {
    return impl_->options;
}

} // namespace gungnir::http::detail
