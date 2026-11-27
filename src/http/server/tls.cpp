#include "internal.hpp"

namespace gungnir::http::detail {

auto Server::Impl::prepare_tls_context() -> void {
    if (!options.tls) {
#ifdef GUNGNIR_WITH_TLS
        tls_context.reset();
#endif

        if (options.http2) {
            throw std::invalid_argument(
                "HTTP/2 transport requires TLS configuration"
            );
        }

        return;
    }

#ifndef GUNGNIR_WITH_TLS
    throw std::logic_error(
        "Gungnir was built without TLS transport support"
    );
#else
#ifdef GUNGNIR_WITH_HTTP2
    if (options.http2) {
        auto& protocols =
            options.tls
                ->alpn_protocols;

        if (
            std::find(
                protocols.begin(),
                protocols.end(),
                "h2"
            ) ==
            protocols.end()
        ) {
            protocols.insert(
                protocols.begin(),
                "h2"
            );
        }
    }
#endif

    tls_context =
        make_tls_context(
            *options.tls
        );
#endif
}

#if defined(GUNGNIR_WITH_TLS)

auto Server::Impl::attach_tls(
    ConnectionState& connection
) noexcept -> bool {
    if (!tls_context) {
        return true;
    }

#ifdef _WIN32
    if (
        static_cast<std::uint64_t>(
            connection.socket
        ) >
        static_cast<std::uint64_t>(
            std::numeric_limits<int>::
                max()
        )
    ) {
        return false;
    }
#endif

    ERR_clear_error();

    SslConnection session{
        SSL_new(
            tls_context.get()
        ),
        &SSL_free
    };

    if (!session) {
        return false;
    }

    if (
        SSL_set_fd(
            session.get(),
            static_cast<int>(
                connection.socket
            )
        ) != 1
    ) {
        return false;
    }

    SSL_set_accept_state(
        session.get()
    );

    SSL_set_mode(
        session.get(),
        SSL_MODE_ENABLE_PARTIAL_WRITE |
            SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER
    );

    connection.tls =
        std::move(session);

    connection.tls_handshake_complete =
        false;

    connection.tls_want_read =
        true;

    connection.tls_want_write =
        false;

    return true;
}

auto Server::Impl::tls_handshake_ready(
    ConnectionState& connection
) noexcept -> bool {
    if (
        !connection.tls ||
        connection
            .tls_handshake_complete
    ) {
        return true;
    }

    connection.tls_want_read =
        false;

    connection.tls_want_write =
        false;

    ERR_clear_error();

    const auto result =
        SSL_accept(
            connection.tls.get()
        );

    if (result == 1) {
        connection
            .tls_handshake_complete =
            true;

        connection.last_activity =
            Clock::now();

#ifdef GUNGNIR_WITH_HTTP2
        if (options.http2) {
            const unsigned char*
                selected = nullptr;

            unsigned int
                selected_length = 0;

            SSL_get0_alpn_selected(
                connection.tls.get(),
                &selected,
                &selected_length
            );

            const std::string_view
                protocol{
                    reinterpret_cast<
                        const char*
                    >(selected),
                    selected_length
                };

            if (protocol == "h2") {
                try {
                    connection.http2 =
                        std::make_shared<
                            Http2Session
                        >(
                            *options.http2,
                            options
                                .max_request_bytes
                        );

                    connection.output =
                        connection.http2
                            ->next_output();

                    connection.output_offset =
                        0;

                    connection.phase_started =
                        Clock::now();

                    observability::
                        global_meter()
                        ->counter(
                            "http.server.protocol.connection.count"
                        )
                        .add(
                            1.0,
                            {
                                {
                                    "protocol",
                                    "h2"
                                }
                            }
                        );
                } catch (...) {
                    close_connection(
                        connection
                    );

                    return false;
                }
            }
        }
#endif

        observability::
            global_meter()
            ->counter(
                "http.server.tls.handshake.count"
            )
            .add(
                1.0,
                {
                    {
                        "outcome",
                        "ok"
                    }
                }
            );

        return true;
    }

    const auto error =
        SSL_get_error(
            connection.tls.get(),
            result
        );

    if (
        error ==
        SSL_ERROR_WANT_READ
    ) {
        connection.tls_want_read =
            true;

        return false;
    }

    if (
        error ==
        SSL_ERROR_WANT_WRITE
    ) {
        connection.tls_want_write =
            true;

        return false;
    }

    observability::
        global_meter()
        ->counter(
            "http.server.tls.handshake.count"
        )
        .add(
            1.0,
            {
                {
                    "outcome",
                    "error"
                }
            }
        );

    close_connection(
        connection
    );

    return false;
}

auto Server::Impl::tls_shutdown_ready(
    ConnectionState& connection
) noexcept -> void {
    if (
        !connection.tls ||
        !connection
            .tls_shutdown_pending
    ) {
        return;
    }

    connection.tls_want_read =
        false;

    connection.tls_want_write =
        false;

    ERR_clear_error();

    const auto status =
        SSL_shutdown(
            connection.tls.get()
        );

    if (status >= 0) {
        close_connection(
            connection
        );

        return;
    }

    const auto error =
        SSL_get_error(
            connection.tls.get(),
            status
        );

    if (
        error ==
        SSL_ERROR_WANT_READ
    ) {
        connection.tls_want_read =
            true;

        return;
    }

    if (
        error ==
        SSL_ERROR_WANT_WRITE
    ) {
        connection.tls_want_write =
            true;

        return;
    }

    close_connection(
        connection
    );
}

#endif

namespace server_internal {

#if defined(GUNGNIR_WITH_TLS)

std::string openssl_error(
    std::string_view prefix
) {
    std::ostringstream message;
    message << prefix;

    bool found = false;

    while (true) {
        const auto code =
            ERR_get_error();

        if (code == 0) {
            break;
        }

        char buffer[
            256
        ]{};

        ERR_error_string_n(
            code,
            buffer,
            sizeof(buffer)
        );

        message <<
            (found ? "; " : ": ") <<
            buffer;

        found = true;
    }

    return message.str();
}

bool alpn_contains(
    const unsigned char* protocols,
    unsigned int protocols_length,
    std::string_view expected
) noexcept {
    unsigned int cursor = 0;

    while (cursor < protocols_length) {
        const auto length =
            static_cast<unsigned int>(
                protocols[cursor]
            );

        ++cursor;

        if (
            length == 0 ||
            cursor + length >
                protocols_length
        ) {
            return false;
        }

        const std::string_view value{
            reinterpret_cast<
                const char*
            >(
                protocols + cursor
            ),
            length
        };

        if (value == expected) {
            return true;
        }

        cursor += length;
    }

    return false;
}

int select_alpn(
    SSL*,
    const unsigned char** output,
    unsigned char* output_length,
    const unsigned char* input,
    unsigned int input_length,
    void* context
) noexcept {
    const auto* configured =
        static_cast<
            const std::vector<
                std::string
            >*
        >(context);

    if (configured == nullptr) {
        return
            SSL_TLSEXT_ERR_NOACK;
    }

    for (
        const auto& protocol :
        *configured
    ) {
        if (
            protocol.size() >
            255 ||
            !alpn_contains(
                input,
                input_length,
                protocol
            )
        ) {
            continue;
        }

        *output =
            reinterpret_cast<
                const unsigned char*
            >(
                protocol.data()
            );

        *output_length =
            static_cast<unsigned char>(
                protocol.size()
            );

        return
            SSL_TLSEXT_ERR_OK;
    }

    return
        SSL_TLSEXT_ERR_NOACK;
}

SslContext make_tls_context(
    const TlsOptions& options
) {
    ERR_clear_error();

    SslContext context{
        SSL_CTX_new(
            TLS_server_method()
        ),
        &SSL_CTX_free
    };

    if (!context) {
        throw std::runtime_error(
            openssl_error(
                "Unable to create TLS server context"
            )
        );
    }

    if (
        SSL_CTX_set_min_proto_version(
            context.get(),
            TLS1_2_VERSION
        ) != 1
    ) {
        throw std::runtime_error(
            openssl_error(
                "Unable to require TLS 1.2 or newer"
            )
        );
    }

    SSL_CTX_set_options(
        context.get(),
        SSL_OP_NO_COMPRESSION
    );

    if (
        !options
            .private_key_password
            .empty()
    ) {
        SSL_CTX_set_default_passwd_cb_userdata(
            context.get(),
            const_cast<char*>(
                options
                    .private_key_password
                    .c_str()
            )
        );

        SSL_CTX_set_default_passwd_cb(
            context.get(),
            [](
                char* buffer,
                int size,
                int,
                void* userdata
            ) -> int {
                if (
                    buffer == nullptr ||
                    size <= 0 ||
                    userdata == nullptr
                ) {
                    return 0;
                }

                const auto* password =
                    static_cast<
                        const char*
                    >(userdata);

                const auto length =
                    std::min<std::size_t>(
                        std::strlen(
                            password
                        ),
                        static_cast<
                            std::size_t
                        >(size - 1)
                    );

                std::memcpy(
                    buffer,
                    password,
                    length
                );

                buffer[length] = '\0';

                return
                    static_cast<int>(
                        length
                    );
            }
        );
    }

    if (
        SSL_CTX_use_certificate_chain_file(
            context.get(),
            options
                .certificate_chain
                .c_str()
        ) != 1
    ) {
        throw std::runtime_error(
            openssl_error(
                "Unable to load TLS certificate chain"
            )
        );
    }

    if (
        SSL_CTX_use_PrivateKey_file(
            context.get(),
            options
                .private_key
                .c_str(),
            SSL_FILETYPE_PEM
        ) != 1
    ) {
        throw std::runtime_error(
            openssl_error(
                "Unable to load TLS private key"
            )
        );
    }

    if (
        SSL_CTX_check_private_key(
            context.get()
        ) != 1
    ) {
        throw std::runtime_error(
            openssl_error(
                "TLS private key does not match certificate"
            )
        );
    }

    SSL_CTX_set_default_passwd_cb(
        context.get(),
        nullptr
    );

    SSL_CTX_set_default_passwd_cb_userdata(
        context.get(),
        nullptr
    );

    if (
        !options
            .client_ca
            .empty()
    ) {
        if (
            SSL_CTX_load_verify_locations(
                context.get(),
                options
                    .client_ca
                    .c_str(),
                nullptr
            ) != 1
        ) {
            throw std::runtime_error(
                openssl_error(
                    "Unable to load TLS client CA bundle"
                )
            );
        }
    }

    if (
        options
            .require_client_certificate
    ) {
        SSL_CTX_set_verify(
            context.get(),
            SSL_VERIFY_PEER |
                SSL_VERIFY_FAIL_IF_NO_PEER_CERT,
            nullptr
        );
    } else {
        SSL_CTX_set_verify(
            context.get(),
            SSL_VERIFY_NONE,
            nullptr
        );
    }

    SSL_CTX_set_alpn_select_cb(
        context.get(),
        &select_alpn,
        const_cast<
            std::vector<
                std::string
            >*
        >(
            &options.alpn_protocols
        )
    );

    return context;
}

#endif

} // namespace server_internal

} // namespace gungnir::http::detail
