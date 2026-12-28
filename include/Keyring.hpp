#pragma once
#include <string>

// The mailbox password, kept in the desktop's own keyring (GNOME Keyring,
// KWallet, KeePassXC) and nowhere else.
//
// Filed under the name the mailbox is signed in with, since that is whose
// password it is.
//
// These calls can wait on the keyring asking to be unlocked, so look a password
// up on a worker thread and not the one that draws the window.
//
// Built without libsecret, `available()` is false and the others fail.
namespace delr::keyring {

bool available();
bool store(const std::string& address, const std::string& password);
// Empty when there is none, or the keyring stayed locked.
std::string lookup(const std::string& address);
bool forget(const std::string& address);

}  // namespace delr::keyring
