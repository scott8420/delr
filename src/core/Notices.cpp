#include "core/Notices.hpp"

#include <nlohmann/json.hpp>

namespace delr::core {

std::vector<Notice> notices() {
    return {
        {
            "GTK 4",
            "LGPL-2.1-or-later",
            "Copyright (C) The GTK Team and contributors",
            "https://www.gtk.org",
            Bond::Linked,
            "The toolkit every window in delr is drawn with."
        },
        {
            "gtkmm 4",
            "LGPL-2.1-or-later",
            "Copyright (C) The gtkmm development team",
            "https://gtkmm.gnome.org",
            Bond::Linked,
            "The C++ binding for GTK, with glibmm, pangomm, cairomm and "
            "libsigc++ alongside it under the same terms."
        },
        {
            "libcurl",
            "curl (MIT/X derivative)",
            "Copyright (C) Daniel Stenberg and many contributors",
            "https://curl.se",
            Bond::Linked,
            "Every fetch delr makes and every email it sends. The one library in "
            "this list that touches the network at all."
        },
        {
            "libsecret",
            "LGPL-2.1-or-later",
            "Copyright (C) The libsecret authors",
            "https://gitlab.gnome.org/GNOME/libsecret",
            Bond::Linked,
            "Puts the mailbox password in your desktop's keyring, so delr never "
            "writes it to a file."
        },
        {
            "OpenSSL",
            "Apache-2.0",
            "Copyright (C) The OpenSSL Project Authors",
            "https://www.openssl.org",
            Bond::Linked,
            "The TLS underneath libcurl. Named separately because the licence "
            "surface of a curl dependency is really its TLS backend, and this "
            "build deliberately chooses the Apache-2.0 one."
        },
        {
            "spdlog",
            "MIT",
            "Copyright (C) 2016 Gabi Melman",
            "https://github.com/gabime/spdlog",
            Bond::Linked,
            "delr's logging. No address, no field value and no page content "
            "ever reaches it -- see the log_ref forms."
        },
        {
            "{fmt}",
            "MIT",
            "Copyright (C) 2012-present Victor Zverovich and contributors",
            "https://fmt.dev",
            Bond::Linked,
            "The formatting library spdlog is built on."
        },
        {
            "nlohmann/json",
            "MIT",
            "Copyright (C) 2013-2023 Niels Lohmann",
            "https://github.com/nlohmann/json",
            Bond::Vendored,
            "Reads and writes every table delr keeps. The only third-party "
            "source carried inside this repository."
        },
        {
            "California data broker registry",
            "Public record",
            "State of California, Privacy Protection Agency",
            "https://cppa.ca.gov",
            Bond::Data,
            "The roster of registered data brokers delr ships with. Public "
            "record, reproduced as published; delr adds no claim of its own to "
            "any row."
        },
    };
}

std::string vendored_json_version() {
    return std::to_string(NLOHMANN_JSON_VERSION_MAJOR) + "." +
           std::to_string(NLOHMANN_JSON_VERSION_MINOR) + "." +
           std::to_string(NLOHMANN_JSON_VERSION_PATCH);
}

const char* bond_name(Bond b) {
    switch (b) {
    case Bond::Linked:   return "linked";
    case Bond::Vendored: return "vendored";
    case Bond::Data:     return "data";
    }
    return "unknown";
}

std::string notices_text() {
    std::string out =
        "delr -- third-party notices\n"
        "\n"
        "delr is built on other people's work. What follows is what is in the\n"
        "binary, how it got there, and the notice each licence asks be carried.\n"
        "\n"
        "  linked    the copy installed on this machine, dynamically linked\n"
        "  vendored  source carried inside delr's own repository\n"
        "  data      shipped content rather than code\n"
        "\n";

    for (const Notice& n : notices()) {
        out += "----------------------------------------------------------\n";
        out += n.name + "  [" + bond_name(n.bond) + "]\n";
        out += "  Licence:    " + n.license + "\n";
        out += "  " + n.copyright + "\n";
        out += "  " + n.url + "\n";
        out += "  " + n.note + "\n";
    }
    out += "----------------------------------------------------------\n";
    return out;
}

}  // namespace delr::core
