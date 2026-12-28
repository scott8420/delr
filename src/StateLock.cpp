#include "StateLock.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace delr {

bool StateLock::try_acquire() {
    if (held()) return true;
    if (m_file.empty()) return false;
    const int fd = ::open(m_file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        return false;
    }
    m_fd = fd;
    return true;
}

void StateLock::release() {
    if (m_fd < 0) return;
    ::close(m_fd);   // drops the lock with it
    m_fd = -1;
}

}  // namespace delr
