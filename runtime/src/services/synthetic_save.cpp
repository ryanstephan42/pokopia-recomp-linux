// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef _WIN32
#include "nxrt/synthetic_save.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"
#include "services_internal.h"
#include "fs_volume.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nxrt::services {
namespace {
using ipc::Request;
using ipc::Response;
using ipc::Service;
namespace rc = fs::rc;
constexpr uint64_t capacity = 1024 * 1024;
constexpr size_t max_entries = 128, max_path = 0x300;
constexpr const char* bundle_name = "synthetic-v1.bundle";
constexpr const char* pending_name = "synthetic-v1.pending";
constexpr const char* lock_name = "synthetic-v1.lock";
constexpr std::array<uint8_t, 16> magic = {'N','X','R','T','-','S','Y','N','T','H','-','S','A','V','E',1};
struct Fd {
    int n = -1;
    explicit Fd(int value = -1) : n(value) {}
    ~Fd() { if (n >= 0) ::close(n); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
};
[[noreturn]] void fail(const char* step) {
    throw std::runtime_error(std::string("synthetic save: ") + step);
}
[[noreturn]] void fail_errno(const char* step) {
    const int code = errno;
    throw std::runtime_error(std::string("synthetic save: ") + step
        + " (errno=" + std::to_string(code) + ": " + std::strerror(code) + ")");
}
bool private_stat(const struct stat& st, bool directory) {
    return (directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode))
        && st.st_uid == geteuid() && !(st.st_mode & 0077)
        && (directory || st.st_nlink == 1);
}
bool valid_path(const std::string& path) {
    if (path.empty() || path[0] != '/' || path.size() > max_path) return false;
    if (path == "/") return true;
    size_t start = 1;
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i != path.size() && path[i] != '/') {
            if (static_cast<unsigned char>(path[i]) < 32 || path[i] == '\\'
                || static_cast<unsigned char>(path[i]) == 127) return false;
            continue;
        }
        const auto component = path.substr(start, i - start);
        if (component.empty() || component == "." || component == ".." || component.size() > 255) return false;
        start = i + 1;
    }
    return true;
}
std::string parent(const std::string& p) {
    const auto at = p.rfind('/');
    return at == 0 ? "/" : p.substr(0, at);
}
bool child(const std::string& path, const std::string& dir) {
    return path != dir && (dir == "/" || path.starts_with(dir + "/"));
}
uint64_t checksum(const uint8_t* p, size_t n) {
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i < n; ++i) hash = (hash ^ p[i]) * 1099511628211ull;
    return hash;
}
void put(std::vector<uint8_t>& out, uint64_t v, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
struct Node { bool dir; std::vector<uint8_t> data; };
struct Store {
    Fd root, lock;
    std::mutex mu;
    std::map<std::string, std::shared_ptr<Node>> tree;
    bool poisoned = false;
    uint64_t used() const {
        uint64_t n = 0;
        for (const auto& [p, node] : tree) { (void)p; n += node->data.size(); }
        return n;
    }
    void inspect() const {
        struct stat st{};
        if (fstat(root.n, &st)) fail_errno("stat private root");
        if (!private_stat(st, true)) fail("root is no longer private");
        Fd scan(openat(root.n, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (scan.n < 0) fail_errno("open root for validation");
        DIR* dir = fdopendir(dup(scan.n));
        if (!dir) fail("list root");
        bool bad = false;
        errno = 0;
        while (auto* entry = readdir(dir)) {
            const std::string name(entry->d_name);
            if (name == "." || name == "..") continue;
            if ((name != bundle_name && name != lock_name) ||
                fstatat(root.n, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) ||
                !private_stat(st, false) || (name == lock_name && st.st_size != 0)) {
                bad = true;
                break;
            }
        }
        const int scan_error = errno;
        closedir(dir);
        if (bad || scan_error) fail("unknown, unsafe or unfinished state in dedicated root");
    }
    explicit Store(const std::string& directory) {
        if (!valid_path(directory) || directory == "/") fail("explicit absolute normalized root required");
        Fd current(open("/", O_PATH | O_DIRECTORY | O_CLOEXEC));
        if (current.n < 0) fail_errno("open root anchor");
        size_t start = 1;
        while (start < directory.size()) {
            auto end = directory.find('/', start);
            if (end == std::string::npos) end = directory.size();
            const auto part = directory.substr(start, end - start);
            const bool final = end == directory.size();
            bool created = false;
            if (final && mkdirat(current.n, part.c_str(), 0700)) {
                if (errno != EEXIST) fail_errno("create dedicated private root");
            } else if (final) {
                created = true;
            }
            const int next = openat(current.n, part.c_str(),
                (final ? O_RDONLY : O_PATH) | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (next < 0) fail_errno("open explicit root without symlinks");
            Fd next_fd(next);
            struct stat component{};
            if (fstat(next, &component)) fail_errno("stat explicit root component");
            if (!S_ISDIR(component.st_mode)) fail("non-directory root component");
            if (created) {
                Fd parent_fd(openat(current.n, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
                if (parent_fd.n < 0) fail_errno("open parent for dedicated root creation");
                if (fsync(parent_fd.n)) fail_errno("persist dedicated root creation");
            }
            ::close(current.n);
            current.n = next;
            next_fd.n = -1;
            start = end + 1;
        }
        root.n = current.n;
        current.n = -1;
        inspect();
        lock.n = openat(root.n, lock_name, O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
        struct stat st{};
        if (lock.n < 0 || fstat(lock.n, &st) || !private_stat(st, false) || st.st_size != 0)
            fail("unsafe lock");
        if (flock(lock.n, LOCK_EX | LOCK_NB)) fail("exclusive process lock unavailable");
        inspect();
        tree["/"] = std::make_shared<Node>(Node{true, {}});
        Fd in(openat(root.n, bundle_name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        if (in.n < 0) {
            if (errno == ENOENT) return;
            fail("open bundle");
        }
        if (fstat(in.n, &st) || !private_stat(st, false) || st.st_size < 28 ||
            static_cast<uint64_t>(st.st_size) > capacity + max_entries * (max_path + 16) + 32)
            fail("unsafe or oversized bundle");
        std::vector<uint8_t> bytes(static_cast<size_t>(st.st_size));
        size_t pos = 0;
        while (pos < bytes.size()) {
            // Identify the synthetic header before reading the rest of a
            // pre-existing file, even when its filename and metadata are safe.
            const auto limit = pos < magic.size() ? magic.size() : bytes.size();
            auto n = ::read(in.n, bytes.data() + pos, limit - pos);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) fail("read bundle");
            pos += static_cast<size_t>(n);
            if (pos == magic.size() && !std::equal(magic.begin(), magic.end(), bytes.begin()))
                fail("not a synthetic v1 bundle");
        }
        pos = 0;
        auto take = [&](unsigned count) {
            if (pos + count > bytes.size() - 8) fail("truncated bundle");
            uint64_t v = 0;
            for (unsigned i = 0; i < count; ++i) v |= uint64_t(bytes[pos++]) << (8 * i);
            return v;
        };
        uint64_t expected = 0;
        for (unsigned i = 0; i < 8; ++i) expected |= uint64_t(bytes[bytes.size() - 8 + i]) << (8 * i);
        if (expected != checksum(bytes.data(), bytes.size() - 8)) fail("bundle checksum mismatch");
        pos = magic.size();
        const auto count = take(4);
        if (count > max_entries) fail("bundle entry limit");
        std::string previous;
        for (uint64_t i = 0; i < count; ++i) {
            const auto kind = take(1), len = take(2), size = take(8);
            if (kind > 1 || !len || len > max_path || size > capacity || (kind == 0 && size))
                fail("invalid bundle entry");
            if (len + size > bytes.size() - 8 - pos) fail("truncated bundle entry");
            std::string path(reinterpret_cast<const char*>(bytes.data() + pos), len);
            pos += len;
            if (!valid_path(path) || path.find('\0') != std::string::npos || path == "/" || path <= previous
                || !tree.contains(parent(path)) || !tree.at(parent(path))->dir)
                fail("invalid bundle tree");
            previous = path;
            auto node = std::make_shared<Node>(Node{kind == 0, {}});
            node->data.assign(bytes.begin() + pos, bytes.begin() + pos + size);
            pos += size;
            tree.emplace(path, std::move(node));
            if (used() > capacity) fail("bundle capacity exceeded");
        }
        if (pos != bytes.size() - 8) fail("trailing bundle bytes");
    }
    uint32_t commit() {
        if (poisoned) return rc::kGenericFailure;
        try {
            inspect();
        } catch (const std::runtime_error& error) {
            NXLOG_E("fs.synthetic", "commit validation failed: %s", error.what());
            return rc::kGenericFailure;
        }
        std::vector<uint8_t> bytes(magic.begin(), magic.end());
        put(bytes, tree.size() - 1, 4);
        for (const auto& [path, node] : tree) {
            if (path == "/") continue;
            put(bytes, node->dir ? 0 : 1, 1);
            put(bytes, path.size(), 2);
            put(bytes, node->data.size(), 8);
            bytes.insert(bytes.end(), path.begin(), path.end());
            bytes.insert(bytes.end(), node->data.begin(), node->data.end());
        }
        put(bytes, checksum(bytes.data(), bytes.size()), 8);
        Fd out(openat(root.n, pending_name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
        if (out.n < 0) return rc::kGenericFailure;
        bool good = true;
        size_t pos = 0;
        while (pos < bytes.size()) {
            const auto n = ::write(out.n, bytes.data() + pos, bytes.size() - pos);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { good = false; break; }
            pos += static_cast<size_t>(n);
        }
        if (good && fsync(out.n)) good = false;
        const int close_result = ::close(out.n);
        out.n = -1;
        if (close_result) good = false;
        if (!good || renameat(root.n, pending_name, root.n, bundle_name)) {
            if (unlinkat(root.n, pending_name, 0) || fsync(root.n)) poisoned = true;
            return rc::kGenericFailure;
        }
        // A directory fsync failure is an indeterminate commit, never success.
        if (fsync(root.n)) { poisoned = true; return rc::kGenericFailure; }
        return 0;
    }
    uint32_t create(const std::string& path, bool dir, int64_t size) {
        if (path == "/" || tree.contains(path)) return rc::kPathAlreadyExists;
        if (size < 0 || uint64_t(size) > capacity || uint64_t(size) > capacity - used()) return rc::kOutOfRange;
        if (tree.size() - 1 >= max_entries) return rc::kOutOfRange;
        auto it = tree.find(parent(path));
        if (it == tree.end() || !it->second->dir) return rc::kPathNotFound;
        tree[path] = std::make_shared<Node>(Node{dir, std::vector<uint8_t>(size)});
        return 0;
    }
    uint32_t remove(const std::string& path, bool dir, bool recursive, bool clean = false) {
        auto it = tree.find(path);
        if (it == tree.end() || it->second->dir != dir) return rc::kPathNotFound;
        if (path == "/" && !clean) return rc::kInvalidArgument;
        for (const auto& [p, n] : tree) {
            if (child(p, path)) {
                if (!recursive) return rc::kDirectoryNotEmpty;
                if (n.use_count() > 1) return rc::kTargetLocked;
            }
        }
        if (!clean && it->second.use_count() > 1) return rc::kTargetLocked;
        for (auto entry = tree.begin(); entry != tree.end();) {
            if (child(entry->first, path) || (!clean && entry->first == path)) entry = tree.erase(entry);
            else ++entry;
        }
        return 0;
    }
    uint32_t rename(const std::string& from, const std::string& to, bool dir) {
        auto it = tree.find(from);
        if (it == tree.end() || it->second->dir != dir) return rc::kPathNotFound;
        if (from == "/" || to == "/" || child(to, from)) return rc::kInvalidArgument;
        if (tree.contains(to)) return rc::kPathAlreadyExists;
        if (!tree.contains(parent(to)) || !tree.at(parent(to))->dir) return rc::kPathNotFound;
        auto next = tree;
        for (const auto& [p, n] : tree) {
            if (p != from && !child(p, from)) continue;
            const auto destination = to + p.substr(from.size());
            if (!valid_path(destination)) return rc::kTooLongPath;
            next.erase(p);
            next.emplace(destination, n);
        }
        tree.swap(next);
        return 0;
    }
};
class File final : public fs::VFile {
    std::shared_ptr<Store> store;
    std::shared_ptr<Node> node;
    uint32_t mode;
public:
    File(std::shared_ptr<Store> s, std::shared_ptr<Node> n, uint32_t m)
        : store(std::move(s)), node(std::move(n)), mode(m) {}
    uint32_t read(int64_t offset, void* dst, uint64_t size, uint64_t* got) override {
        std::lock_guard guard(store->mu);
        *got = 0;
        if (!(mode & fs::kModeRead)) return rc::kReadNotPermitted;
        if (offset < 0 || uint64_t(offset) > capacity || size > capacity) return rc::kOutOfRange;
        const auto off = static_cast<uint64_t>(offset);
        *got = off >= node->data.size() ? 0 : std::min<uint64_t>(size, node->data.size() - off);
        if (*got) std::memcpy(dst, node->data.data() + off, *got);
        return 0;
    }
    uint32_t write(int64_t offset, const void* src, uint64_t size) override {
        std::lock_guard guard(store->mu);
        if (!(mode & fs::kModeWrite)) return rc::kWriteNotPermitted;
        if (offset < 0 || uint64_t(offset) > capacity || size > capacity - uint64_t(offset)) return rc::kOutOfRange;
        const auto end = uint64_t(offset) + size;
        if (end > node->data.size()) {
            if (!(mode & fs::kModeAppend)) return rc::kNoAppend;
            if (!size) return 0;
            if (end - node->data.size() > capacity - store->used()) return rc::kOutOfRange;
            node->data.resize(end);
        }
        if (size) std::memcpy(node->data.data() + offset, src, size);
        return 0;
    }
    uint32_t flush() override { return 0; } // Staged memory only; IFileSystem::Commit is the durability boundary.
    uint32_t set_size(int64_t size) override {
        std::lock_guard guard(store->mu);
        if (!(mode & fs::kModeWrite)) return rc::kWriteNotPermitted;
        if (size < 0 || uint64_t(size) > capacity) return rc::kOutOfRange;
        if (uint64_t(size) > node->data.size() && uint64_t(size) - node->data.size() > capacity - store->used())
            return rc::kOutOfRange;
        node->data.resize(size);
        return 0;
    }
    uint32_t get_size(int64_t* size) override {
        std::lock_guard guard(store->mu);
        *size = node->data.size();
        return 0;
    }
};
bool path_arg(Request& req, size_t index, std::string& path) {
    const auto b = req.in_buf(index);
    if (!b.addr || !b.size) return false;
    std::array<char, max_path + 1> bytes;
    const auto count = std::min<uint64_t>(b.size, bytes.size());
    if (!mem::copy_from_guest(b.addr, bytes.data(), count)) {
        NXLOG_W("fs.synthetic", "path input is not owned readable guest memory");
        return false;
    }
    const auto* p = bytes.data();
    const auto* end = static_cast<const char*>(std::memchr(p, 0, count));
    if (!end) return false;
    path.assign(p, end);
    return valid_path(path);
}
std::shared_ptr<Service> file_service(std::shared_ptr<fs::VFile> file) {
    return make_iface("nn::fssrv::sf::IFile", [file](Service& s) {
        s.add_cmd(0, "Read", [file](Request& req, Response& rsp) -> uint32_t {
            if (req.in_size < 24) return rc::kInvalidArgument;
            const auto b = req.out_buf(0);
            const auto size = req.arg<uint64_t>(16);
            if ((!b.addr && size) || b.size < size) return rc::kInvalidArgument;
            if (size > capacity) return rc::kOutOfRange;
            std::vector<uint8_t> bytes(size);
            uint64_t got = 0;
            const auto result = file->read(req.arg<int64_t>(8), bytes.data(), size, &got);
            if (result) return result;
            if (got && !mem::copy_to_guest(b.addr, bytes.data(), got)) {
                NXLOG_W("fs.synthetic", "file output is not owned writable guest memory");
                return rc::kInvalidArgument;
            }
            rsp.push(got);
            return 0;
        });
        s.add_cmd(1, "Write", [file](Request& req, Response&) -> uint32_t {
            if (req.in_size < 24 || (req.arg<uint32_t>(0) & ~1u)) return rc::kInvalidArgument;
            const auto b = req.in_buf(0);
            const auto size = req.arg<uint64_t>(16);
            if ((!b.addr && size) || b.size < size) return rc::kInvalidArgument;
            if (size > capacity) return rc::kOutOfRange;
            std::vector<uint8_t> bytes(size);
            if (size && !mem::copy_from_guest(b.addr, bytes.data(), size)) {
                NXLOG_W("fs.synthetic", "file input is not owned readable guest memory");
                return rc::kInvalidArgument;
            }
            const auto result = file->write(req.arg<int64_t>(8), bytes.data(), size);
            return result ? result : ((req.arg<uint32_t>(0) & 1) ? file->flush() : 0);
        });
        s.add_cmd(2, "Flush", [file](Request&, Response&) { return file->flush(); });
        s.add_cmd(3, "SetSize", [file](Request& req, Response&) {
            return req.in_size < 8 ? rc::kInvalidArgument : file->set_size(req.arg<int64_t>(0));
        });
        s.add_cmd(4, "GetSize", [file](Request&, Response& rsp) {
            int64_t size = 0;
            const auto result = file->get_size(&size);
            if (!result) rsp.push(size);
            return result;
        });
    });
}
std::shared_ptr<Service> directory_service(std::vector<fs::DirItem> items) {
    auto list = std::make_shared<std::vector<fs::DirItem>>(std::move(items));
    auto pos = std::make_shared<size_t>(0);
    auto mu = std::make_shared<std::mutex>();
    return make_iface("nn::fssrv::sf::IDirectory", [list, pos, mu](Service& s) {
        s.add_cmd(0, "Read", [list, pos, mu](Request& req, Response& rsp) -> uint32_t {
            std::lock_guard guard(*mu);
            const auto b = req.out_buf(0);
            if (!b.addr && b.size) return rc::kInvalidArgument;
            const size_t n = std::min<uint64_t>(b.size / 0x310, list->size() - *pos);
            std::vector<uint8_t> bytes(n * 0x310);
            for (size_t i = 0; i < n; ++i) {
                auto* out = bytes.data() + i * 0x310;
                const auto& item = (*list)[*pos + i];
                std::memset(out, 0, 0x310);
                std::memcpy(out, item.name.data(), item.name.size());
                out[0x304] = item.is_dir ? 0 : 1;
                std::memcpy(out + 0x308, &item.size, 8);
            }
            if (n && !mem::copy_to_guest(b.addr, bytes.data(), bytes.size())) {
                NXLOG_W("fs.synthetic", "directory output is not owned writable guest memory");
                return rc::kInvalidArgument;
            }
            *pos += n;
            rsp.push<int64_t>(n);
            return 0;
        });
        s.add_cmd(1, "GetEntryCount", [list](Request&, Response& rsp) -> uint32_t {
            rsp.push<int64_t>(list->size());
            return 0;
        });
    });
}
std::shared_ptr<Service> filesystem_service(std::shared_ptr<Store> store) {
    return make_iface("nn::fssrv::sf::IFileSystem", [store](Service& s) {
        for (uint32_t command = 0; command <= 13; ++command) {
            s.add_cmd(command, "SyntheticSave", [store, command](Request& req, Response& rsp) -> uint32_t {
                std::lock_guard guard(store->mu);
                std::string p, to;
                if (command != 10 && !path_arg(req, 0, p)) return rc::kInvalidArgument;
                if ((command == 5 || command == 6) && !path_arg(req, 1, to)) return rc::kInvalidArgument;
                switch (command) {
                case 0:
                    if (req.in_size < 16 || req.arg<uint32_t>(0)) return rc::kInvalidArgument;
                    return store->create(p, false, req.arg<int64_t>(8));
                case 1: return store->remove(p, false, false);
                case 2: return store->create(p, true, 0);
                case 3: return store->remove(p, true, false);
                case 4: return store->remove(p, true, true);
                case 5: return store->rename(p, to, false);
                case 6: return store->rename(p, to, true);
                case 7:
                    if (!store->tree.contains(p)) return rc::kPathNotFound;
                    rsp.push<uint32_t>(store->tree.at(p)->dir ? 0 : 1);
                    return 0;
                case 8: {
                    if (req.in_size < 4) return rc::kInvalidArgument;
                    const auto mode = req.arg<uint32_t>(0);
                    if (!(mode & 3) || (mode & ~7u) || ((mode & 4) && !(mode & 2))) return rc::kInvalidArgument;
                    const auto it = store->tree.find(p);
                    if (it == store->tree.end() || it->second->dir) return rc::kPathNotFound;
                    rsp.push_object(file_service(std::make_shared<File>(store, it->second, mode)));
                    return 0;
                }
                case 9: {
                    if (req.in_size < 4) return rc::kInvalidArgument;
                    const auto mode = req.arg<uint32_t>(0);
                    if (!(mode & 3) || (mode & ~3u)) return rc::kInvalidArgument;
                    if (!store->tree.contains(p) || !store->tree.at(p)->dir) return rc::kPathNotFound;
                    std::vector<fs::DirItem> items;
                    for (const auto& [path, node] : store->tree)
                        if (path != "/" && parent(path) == p && (mode & (node->dir ? 1 : 2)))
                            items.push_back({path.substr(path.rfind('/') + 1), node->dir, static_cast<int64_t>(node->data.size())});
                    rsp.push_object(directory_service(std::move(items)));
                    return 0;
                }
                case 10: return store->commit();
                case 11:
                case 12:
                    if (!store->tree.contains(p)) return rc::kPathNotFound;
                    rsp.push<int64_t>(command == 11 ? capacity - store->used() : capacity);
                    return 0;
                case 13: return store->remove(p, true, true, true);
                }
                return rc::kNotImplemented;
            });
        }
    });
}
} // namespace
bool register_synthetic_save_service(const std::string& directory, std::string* error) {
    try {
        if (ipc::has_service("fs-test")) fail("fs-test already registered");
        auto store = std::make_shared<Store>(directory);
        add("fs-test", [store] { return filesystem_service(store); });
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        NXLOG_E("fs.synthetic", "registration failed: %s", e.what());
        if (error) *error = e.what();
        return false;
    }
}
} // namespace nxrt::services
#endif
