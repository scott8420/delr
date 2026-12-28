#pragma once
#include <string>

// Who may write the caseload right now.
//
// The window keeps the caseload in memory and saves the whole of it, so a
// second process writing the same file would have its work overwritten without
// a word. The window holds this for as long as it is open; `--run-due` takes it
// for the moment it applies a result, and stands down when it cannot.
//
// An flock, so the kernel drops it when a process dies. There is no stale lock
// to clean up by hand.
namespace delr {

class StateLock {
public:
    explicit StateLock(std::string file) : m_file(std::move(file)) {}
    ~StateLock() { release(); }
    StateLock(const StateLock&) = delete;
    StateLock& operator=(const StateLock&) = delete;

    bool try_acquire();   // never waits
    void release();
    bool held() const { return m_fd >= 0; }

private:
    std::string m_file;
    int         m_fd = -1;
};

}  // namespace delr
