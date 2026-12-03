// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn_subgroup.h"
#include "nvn_shaders.h"
#include "nxrt/config.h"
#include "test_framework.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <vector>
#ifdef NXRT_SUBGROUP_DEVICE_TEST
#include "nvn_app.h"
#include "nvn_pipeline.h"
#include "subgroup_refusal.comp.h"
#endif

NXTEST_GROUP(gfx_nvn_subgroup)
using namespace nxrt;
using namespace nxrt::nvn::be;

namespace {
std::vector<uint32_t> ballot_shader(uint32_t model) {
    // Admission-only instruction fixture, not an executable shader.
    return {0x07230203, 0x00010300, 0, 8, 0,
            (2u << 16) | 17, 1, (2u << 16) | 17, 61, (2u << 16) | 17, 64,
            (5u << 16) | 15, model, 1, 0x6e69616d, 0,
            (5u << 16) | 339, 2, 3, 4, 5};
}
gfx::DeviceLimitsExt fixed64() {
    gfx::DeviceLimitsExt limits{};
    limits.subgroup_size = limits.min_subgroup_size = limits.max_subgroup_size = 64;
    limits.subgroup_stages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    limits.subgroup_ops = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT;
    return limits;
}
}

NXTEST(subgroup_specialization_is_explicit_not_a_native_width_guess) {
    uint32_t width = 99;
    CHECK(parse_shader_subgroup_size("64\n", width) && width == 64);
    CHECK(parse_shader_subgroup_size(" \r\n32\t", width) && width == 32);
    for (const auto* invalid : {"", "native", "16", "064", "64\n32", "64 junk"}) {
        CHECK(!parse_shader_subgroup_size(invalid, width));
        CHECK(width == 0);
    }
    auto limits = fixed64();
    auto words = ballot_shader(5);
    std::string error;
    CHECK(!validate_shader_subgroups(words, limits, 0, true, error));
    CHECK(error.find("subgroup_size.txt") != std::string::npos);
    CHECK(!validate_shader_subgroups(words, limits, 32, true, error));
    CHECK(error.find("width") != std::string::npos);
    CHECK(validate_shader_subgroups(words, limits, 64, true, error));
    CHECK(error.empty());
    // Unspecialized PC legacy policy remains explicit and unchanged.
    CHECK(validate_shader_subgroups(words, limits, 0, false, error));
}

NXTEST(subgroup_operations_stage_and_required_size_are_independent_gates) {
    auto limits = fixed64();
    std::string error;
    CHECK(!validate_shader_subgroups(ballot_shader(0), limits, 64, true, error));
    CHECK(error.find("stage") != std::string::npos);
    limits.subgroup_ops = VK_SUBGROUP_FEATURE_BASIC_BIT;
    CHECK(!validate_shader_subgroups(ballot_shader(5), limits, 64, true, error));
    CHECK(error.find("operations") != std::string::npos);
    limits = fixed64();
    limits.subgroup_size_control = true;
    limits.min_subgroup_size = 32;
    limits.required_subgroup_stages = VK_SHADER_STAGE_COMPUTE_BIT;
    CHECK(validate_shader_subgroups(ballot_shader(5), limits, 32, true, error));
    CHECK(required_shader_subgroup_size(limits, 32, VK_SHADER_STAGE_COMPUTE_BIT) == 32);
    CHECK(!validate_shader_subgroups(ballot_shader(4), limits, 32, true, error));
    CHECK(required_shader_subgroup_size(limits, 32, VK_SHADER_STAGE_FRAGMENT_BIT) == 0);
    CHECK(required_shader_subgroup_size(limits, 64, VK_SHADER_STAGE_COMPUTE_BIT) == 64);
    limits.subgroup_size_control = false;
    CHECK(!validate_shader_subgroups(ballot_shader(5), limits, 32, true, error));
}

NXTEST(subgroup_independent_shaders_and_bad_instructions_do_not_bypass_admission) {
    auto limits = fixed64();
    std::string error;
    std::vector<uint32_t> independent{0x07230203, 0x00010300, 0, 8, 0,
                                     (2u << 16) | 17, 1, (5u << 16) | 15, 0, 1, 0x6e69616d, 0};
    CHECK(validate_shader_subgroups(independent, limits, 0, true, error));
    auto blanket = independent;
    blanket.insert(blanket.begin() + 5, {(2u << 16) | 17, 61, (2u << 16) | 17, 64});
    CHECK(validate_shader_subgroups(blanket, limits, 0, true, error));
    independent.insert(independent.end(), {(4u << 16) | 71, 2, 11, 41});  // SubgroupLocalInvocationId
    CHECK(!validate_shader_subgroups(independent, limits, 0, true, error));
    auto truncated = ballot_shader(5);
    truncated.pop_back();
    CHECK(!validate_shader_subgroups(truncated, limits, 64, true, error));
    auto extension = ballot_shader(5);
    extension.insert(extension.end(), {(2u << 16) | 17, 5297});
    CHECK(!validate_shader_subgroups(extension, limits, 64, true, error));
    CHECK(error.find("extension") != std::string::npos);
}

NXTEST(production_cache_reads_explicit_specialization_and_refuses_invalid_sidecars) {
    namespace fs = std::filesystem;
    struct Fixture {
        fs::path root = fs::path("build") / ("subgroup-cache-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        bool owned = false;
        std::string threads = config_get_str("nvn", "shader_preload_threads", "6");
        std::string order = config_get_str("nvn", "shader_order", "shader_order.txt");
        std::string override_dir = config_get_str("nvn", "shader_override", "");
        Fixture() {
            std::error_code error;
            fs::create_directories("build", error);
            owned = fs::create_directory(root, error);
        }

        ~Fixture() {
            config_set("nvn", "shader_preload_threads", threads.c_str());
            config_set("nvn", "shader_order", order.c_str());
            config_set("nvn", "shader_override", override_dir.c_str());
            std::error_code error;
            if (owned) fs::remove_all(root, error);
        }
    } fixture;
    REQUIRE(fixture.owned);
    config_set("nvn", "shader_preload_threads", "0");
    config_set("nvn", "shader_override", "");
    config_set("nvn", "shader_order", (fixture.root / "order.txt").string().c_str());
    {
        std::ofstream results(fixture.root / "results.tsv");
        results << "hash\tresources\n";
        REQUIRE(results.good());
    }
    {
        ShaderCache unmarked;
        REQUIRE(unmarked.open(fixture.root.string()));
        CHECK(unmarked.subgroup_size() == 0);
    }
    for (const auto* text : {"32\n", "64\n", "native\n", "64\n32\n", ""}) {
        {
            std::ofstream marker(fixture.root / "subgroup_size.txt", std::ios::trunc);
            marker << text;
            REQUIRE(marker.good());
        }
        uint32_t expected = 0;
        const bool valid = parse_shader_subgroup_size(text, expected);
        ShaderCache cache;
        CHECK(cache.open(fixture.root.string()) == valid);
        CHECK(cache.subgroup_size() == expected);
    }
    {
        std::ofstream marker(fixture.root / "subgroup_size.txt", std::ios::trunc);
        marker << "64\n";
        REQUIRE(marker.good());
    }
    config_set("nvn", "shader_override", fixture.root.string().c_str());
    ShaderCache mixed;
    CHECK(!mixed.open(fixture.root.string()));
}

#ifdef NXRT_SUBGROUP_DEVICE_TEST
namespace {
PFN_vkCreateShaderModule real_create_module = nullptr;
unsigned module_calls = 0;
VKAPI_ATTR VkResult VKAPI_CALL observe_module(VkDevice device, const VkShaderModuleCreateInfo* info,
    const VkAllocationCallbacks* allocator, VkShaderModule* module) {
    ++module_calls;
    return real_create_module(device, info, allocator, module);
}
}

NXTEST(production_renderer_refuses_incompatible_specialization_before_vulkan_module_creation) {
    if (!std::getenv("VK_DRIVER_FILES") || !std::getenv("NXRT_NVN_SHADER_CACHE")) {
        nxtest::skip("explicit software ICD and owned specialized cache required for live module admission");
        return;
    }
    nvnapp::App app;
    nvnapp::App::Opts options;
    options.width = options.height = 16;
    REQUIRE(app.init(options));
    REQUIRE(app.dev->properties().deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU);
    REQUIRE(shader_cache().subgroup_size() == 64);
    const auto& limits = app.dev->limits_ext();
    REQUIRE(limits.subgroup_size != 64 &&
            !required_shader_subgroup_size(limits, 64, VK_SHADER_STAGE_COMPUTE_BIT));
    ShaderInfo shader;
    shader.hash = "owned-subgroup-refusal";
    shader.spirv.assign(std::begin(subgroup_refusal_comp), std::end(subgroup_refusal_comp));
    real_create_module = vkCreateShaderModule;
    module_calls = 0;
    vkCreateShaderModule = observe_module;
    const auto module = gpu::shader_module(&shader);
    vkCreateShaderModule = real_create_module;
    CHECK(module == VK_NULL_HANDLE);
    CHECK(module_calls == 0);
    CHECK(app.validation().errors == 0 && app.validation().warnings == 0);
    app.shutdown();
}
#endif
