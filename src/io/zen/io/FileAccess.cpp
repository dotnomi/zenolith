// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/FileAccess.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zen::io {

namespace {

constexpr std::uintmax_t kMaxFileSize = std::uintmax_t{4} << 30; // 4 GiB

std::string errnoText() { return std::strerror(errno); }

} // namespace

Bytes readFile(const std::filesystem::path& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        throw FormatError("The file cannot be read: " + ec.message());
    }
    if (size > kMaxFileSize) {
        throw FormatError("The file is too large.");
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw FormatError("The file cannot be opened.");
    }
    Bytes data(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (static_cast<std::uintmax_t>(in.gcount()) != size) {
        throw FormatError("The file could not be read completely.");
    }
    return data;
}

void writeFileAtomic(const std::filesystem::path& path, ByteSpan data) {
    const auto dir = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
    std::string tmpl = (dir / ("." + path.filename().string() + ".XXXXXX")).string();
    const int fd = ::mkstemp(tmpl.data());
    if (fd < 0) {
        throw FormatError("Cannot create a file in the target folder: " + errnoText());
    }
    auto fail = [&](const std::string& what) {
        const std::string reason = errnoText();
        ::close(fd);
        ::unlink(tmpl.c_str());
        throw FormatError(what + ": " + reason);
    };

    std::size_t written = 0;
    while (written < data.size()) {
        const ssize_t n = ::write(fd, data.data() + written, data.size() - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            fail("Writing failed");
        }
        written += static_cast<std::size_t>(n);
    }
    // Keep the permissions of an existing file, otherwise 0644 (respecting the umask).
    struct stat st {};
    if (::stat(path.c_str(), &st) == 0) {
        ::fchmod(fd, st.st_mode & 07777);
    } else {
        const mode_t mask = ::umask(0);
        ::umask(mask);
        ::fchmod(fd, 0666 & ~mask);
    }
    if (::fsync(fd) != 0) {
        fail("Data could not be written to disk");
    }
    if (::close(fd) != 0) {
        const std::string reason = errnoText();
        ::unlink(tmpl.c_str());
        throw FormatError("Closing failed: " + reason);
    }
    if (::rename(tmpl.c_str(), path.c_str()) != 0) {
        const std::string reason = errnoText();
        ::unlink(tmpl.c_str());
        throw FormatError("The file could not be replaced: " + reason);
    }
    // Make the directory entry durable.
    const int dirFd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY);
    if (dirFd >= 0) {
        ::fsync(dirFd);
        ::close(dirFd);
    }
}

} // namespace zen::io
