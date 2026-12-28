#include "Keyring.hpp"

#ifdef DELR_HAVE_SECRET
#include <libsecret/secret.h>
#endif

namespace delr::keyring {

#ifndef DELR_HAVE_SECRET

bool        available()                                { return false; }
bool        store(const std::string&, const std::string&) { return false; }
std::string lookup(const std::string&)                 { return {}; }
bool        forget(const std::string&)                 { return false; }

#else

namespace {
const SecretSchema* schema() {
    static const SecretSchema s = {
        "io.github.scott8420.delr.Mail", SECRET_SCHEMA_NONE,
        {{"address", SECRET_SCHEMA_ATTRIBUTE_STRING},
         {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING}},
        0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    return &s;
}
}  // namespace

bool available() { return true; }

bool store(const std::string& address, const std::string& password) {
    GError* err = nullptr;
    const bool ok = secret_password_store_sync(
        schema(), SECRET_COLLECTION_DEFAULT, "delr mailbox", password.c_str(),
        nullptr, &err, "address", address.c_str(), nullptr);
    if (err) g_error_free(err);
    return ok;
}

std::string lookup(const std::string& address) {
    GError* err = nullptr;
    gchar* p = secret_password_lookup_sync(schema(), nullptr, &err, "address",
                                           address.c_str(), nullptr);
    if (err) g_error_free(err);
    std::string out = p ? p : "";
    if (p) secret_password_free(p);   // wipes it
    return out;
}

bool forget(const std::string& address) {
    GError* err = nullptr;
    secret_password_clear_sync(schema(), nullptr, &err, "address", address.c_str(),
                               nullptr);
    const bool ok = (err == nullptr);
    if (err) g_error_free(err);
    return ok;
}

#endif

}  // namespace delr::keyring
