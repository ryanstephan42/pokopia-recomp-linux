// SPDX-License-Identifier: GPL-3.0-or-later
#include "proof.h"
#include "nxrt/synthetic_save.h"
#include "nxrt/hipc.h"
#include "nxrt/ipc.h"
#include "nxrt/memory.h"
#include "nxrt/log.h"
#include "fs_volume.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace nxrt::android_save_proof {
namespace {
namespace rc = services::fs::rc;
void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("synthetic save proof: " + message);
}
template<class T> T get(const hipc::Message& reply, size_t offset = 16) {
    require(reply.raw.size() >= offset + sizeof(T), "short reply");
    T value;
    std::memcpy(&value, reply.raw.data() + offset, sizeof value);
    return value;
}
struct Client {
    uint32_t server = 0;
    std::vector<uint32_t> handles;
    uint8_t* buffers = nullptr;
    Client(const std::string& directory) {
        require(!mem::initialised(), "proof requires exclusive owned runtime");
        require(mem::init(), "production memory initialization");
        try {
            buffers = reinterpret_cast<uint8_t*>(mem::alloc_kernel(0x10000));
            require(buffers != nullptr, "production IPC buffers");
            std::string error;
            const bool registered = services::register_synthetic_save_service(directory, &error);
            require(registered, "registration: " + error);
            require(!ipc::connect_named_port("fs-test", &server), "connect fs-test");
            handles.push_back(server);
        } catch (...) {
            ipc::registry_reset();
            mem::shutdown();
            throw;
        }
    }
    ~Client() {
        for (auto handle : handles) kernel::handle_close(handle);
        ipc::registry_reset();
        mem::shutdown();
    }
    hipc::Message call(uint32_t handle, uint32_t command,
        std::initializer_list<uint64_t> arguments = {}, const std::string& path = {},
        const std::string& to = {}, const std::string& input = {}, size_t output = 0,
        uint32_t expected = 0) {
        hipc::Message request, reply;
        request.type = 4;
        request.raw.resize(16 + arguments.size() * 8);
        const uint32_t header[] = {0x49434653, 0, command, 0};
        std::memcpy(request.raw.data(), header, sizeof header);
        size_t at = 16;
        for (auto value : arguments) {
            std::memcpy(request.raw.data() + at, &value, 8);
            at += 8;
        }
        std::memset(buffers, 0, 0x10000);
        auto send = [&](size_t offset, const std::string& value, bool nul) {
            require(value.size() + size_t(nul) <= 0x1000, "input fixture bound");
            std::memcpy(buffers + offset, value.data(), value.size());
            request.send.push_back({reinterpret_cast<uintptr_t>(buffers + offset), value.size() + size_t(nul), 0});
        };
        if (!path.empty()) send(0, path, true);
        if (!to.empty()) send(0x1000, to, true);
        if (!input.empty()) send(0x2000, input, false);
        require(output <= 0x8000, "output fixture bound");
        if (output) request.recv.push_back({reinterpret_cast<uintptr_t>(buffers + 0x4000), output, 0});
        alignas(16) std::array<uint32_t, 128> words{};
        std::string error;
        require(hipc::build(request, words.data(), words.size(), &error) != 0, "build HIPC " + error);
        require(!ipc::send_sync_request(nullptr, handle, reinterpret_cast<uintptr_t>(words.data()), sizeof words),
                "send production HIPC");
        require(hipc::parse(words.data(), words.size(), reply, &error), "parse HIPC " + error);
        require(get<uint32_t>(reply, 0) == 0x4f434653, "SFCO");
        const auto result = get<uint32_t>(reply, 8);
        require(result == expected, "command " + std::to_string(command) + " result "
                + std::to_string(result) + " expected " + std::to_string(expected));
        for (auto h : reply.move) handles.push_back(h);
        return reply;
    }
    uint32_t open(const std::string& path, uint32_t mode) {
        auto reply = call(server, 8, {mode}, path);
        require(reply.move.size() == 1, "IFile moved session");
        return reply.move[0];
    }
    void close(uint32_t h) {
        kernel::handle_close(h);
        handles.erase(std::remove(handles.begin(), handles.end(), h), handles.end());
    }
    void check(uint32_t file, const std::string& expected) {
        require(get<int64_t>(call(file, 4)) == static_cast<int64_t>(expected.size()), "GetSize");
        auto reply = call(file, 0, {0, 0, expected.size() + 8}, {}, {}, {}, expected.size() + 8);
        require(get<uint64_t>(reply) == expected.size(), "short positioned Read at EOF");
        require(!std::memcmp(buffers + 0x4000, expected.data(), expected.size()), "synthetic payload mismatch");
    }
};
constexpr const char* payload = "NXRT synthetic save v1: owned deterministic bytes\n";
// Deliberately retained: the uncommitted stage must leave live staged state until
// the caller actually terminates this process, not merely closes an interface.
std::unique_ptr<Client> live;
void core_cases(Client& c) {
    const auto fs = c.server;
    c.call(fs, 13, {}, "/");
    c.call(fs, 2, {}, "/checks");
    c.call(fs, 0, {0, 4}, "/checks/a");
    auto rw = c.open("/checks/a", 3);
    auto ro = c.open("/checks/a", 1);
    c.call(rw, 1, {0, 1, 2}, {}, {}, "xy");
    c.check(ro, std::string("\0xy\0", 4));
    c.call(rw, 1, {0, 4, 1}, {}, {}, "z", 0, rc::kNoAppend);
    c.call(ro, 1, {0, 0, 1}, {}, {}, "z", 0, rc::kWriteNotPermitted);
    c.call(rw, 0, {0, uint64_t(-1), 1}, {}, {}, {}, 1, rc::kOutOfRange);
    c.call(rw, 1, {0, uint64_t(std::numeric_limits<int64_t>::max()), 1}, {}, {}, "z", 0, rc::kOutOfRange);
    c.call(rw, 3, {uint64_t(-1)}, {}, {}, {}, 0, rc::kOutOfRange);
    c.call(rw, 3, {1024 * 1024 + 1}, {}, {}, {}, 0, rc::kOutOfRange);
    c.call(fs, 0, {0, 1024 * 1024 + 1}, "/checks/too-big", {}, {}, 0, rc::kOutOfRange);
    c.call(fs, 2, {}, "/checks/../escape", {}, {}, 0, rc::kInvalidArgument);
    c.call(fs, 8, {4}, "/checks/a", {}, {}, 0, rc::kInvalidArgument);
    c.call(fs, 5, {}, "/checks/a", "/checks/b");
    c.call(rw, 3, {2});
    c.check(ro, std::string("\0x", 2));
    auto append = c.open("/checks/b", 7);
    c.call(append, 1, {1, 4, 1}, {}, {}, "z");
    c.check(ro, std::string("\0x\0\0z", 5));
    c.call(append, 2);
    c.call(fs, 3, {}, "/checks", {}, {}, 0, rc::kDirectoryNotEmpty);
    c.call(fs, 1, {}, "/checks/b", {}, {}, 0, rc::kTargetLocked);
    const auto dir = c.call(fs, 9, {3}, "/checks").move.at(0);
    require(get<int64_t>(c.call(dir, 1)) == 1, "directory count");
    require(get<int64_t>(c.call(dir, 0, {}, {}, {}, {}, 0x620)) == 1, "directory read count");
    require(std::string(reinterpret_cast<char*>(c.buffers + 0x4000)) == "b"
        && c.buffers[0x4000 + 0x304] == 1, "directory wire entry");
    require(get<int64_t>(c.call(dir, 0, {}, {}, {}, {}, 0x310)) == 0, "directory cursor EOF");
    c.close(dir);
    c.close(rw);
    c.close(ro);
    c.close(append);
    c.call(fs, 6, {}, "/checks", "/renamed-checks");
    require(get<uint32_t>(c.call(fs, 7, {}, "/renamed-checks/b")) == 1, "entry type");
    c.call(fs, 4, {}, "/renamed-checks");
    for (unsigned i = 0; i < 128; ++i) c.call(fs, 0, {0, 0}, "/entry" + std::to_string(i));
    c.call(fs, 2, {}, "/overflow", {}, {}, 0, rc::kOutOfRange);
    c.call(fs, 13, {}, "/");
    require(get<int64_t>(c.call(fs, 11, {}, "/")) == 1024 * 1024, "free bytes after clean");
    auto big = c.call(fs, 0, {0, 1024 * 1024}, "/big");
    (void)big;
    c.call(fs, 0, {0, 1}, "/overflow", {}, {}, 0, rc::kOutOfRange);
    c.call(fs, 1, {}, "/big");
    c.call(fs, 10);
}
}
std::string run(const std::string& directory, const std::string& stage) {
    require(!live, "uncommitted stage already retained");
    require(stage == "seed" || stage == "uncommitted" || stage == "verify" || stage == "self-test", "unknown stage");
    LogOptions logging;
    logging.path = "";
    log_init(logging);
    auto c = std::make_unique<Client>(directory);
    if (stage == "self-test") {
        core_cases(*c);
        return "PASS synthetic save self-test: production HIPC modes/bounds/tree/handles/list/capacity/commit";
    }
    if (stage == "seed") {
        c->call(c->server, 2, {}, "/synthetic");
        c->call(c->server, 0, {0, std::strlen(payload)}, "/synthetic/state");
        auto f = c->open("/synthetic/state", 3);
        c->call(f, 1, {1, 0, std::strlen(payload)}, {}, {}, payload);
        c->check(f, payload);
        c->call(c->server, 10);
        return "PASS synthetic save seed: IFileSystem Commit durably published deterministic data";
    }
    auto f = c->open("/synthetic/state", 3);
    c->check(f, payload);
    require(get<int64_t>(c->call(c->server, 12, {}, "/")) == 1024 * 1024, "total capacity");
    if (stage == "uncommitted") {
        const std::string staged = "UNCOMMITTED SYNTHETIC DATA";
        c->call(f, 3, {staged.size()});
        c->call(f, 1, {1, 0, staged.size()}, {}, {}, staged);
        c->check(f, staged);
        c->call(c->server, 2, {}, "/uncommitted-only");
        live = std::move(c);
        return "PASS synthetic save uncommitted: modified state retained live; terminate process before verify";
    }
    c->call(c->server, 7, {}, "/uncommitted-only", {}, {}, 0, rc::kPathNotFound);
    return "PASS synthetic save verify: committed bytes survived actual process restart; staged changes absent";
}
}
