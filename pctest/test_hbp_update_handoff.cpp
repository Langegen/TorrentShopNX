// clang++ -std=c++17 pctest/test_hbp_update_handoff.cpp source/utils/hash_utils.cpp -o /tmp/test_hbp_handoff
#include "../source/download/hbp_update_handoff.hpp"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <iterator>

int main(int argc, char** argv) {
    assert(argc == 2 || argc == 3); // caller supplies a disposable, unique test directory
    namespace hbp = download::hbp;
    namespace fs = std::filesystem;
    using hbp::candidate;
    const auto receiver = fs::path(argv[1]) / "receiver.nro";
    assert(!hbp::receiverSupportsHandoff(receiver));
    std::ofstream(receiver, std::ios::binary) << "HBP-UPDATE-1";
    assert(!hbp::receiverSupportsHandoff(receiver));
    std::ofstream(receiver, std::ios::binary) << "--hbp-update";
    assert(!hbp::receiverSupportsHandoff(receiver));
    std::ofstream(receiver, std::ios::binary)
        << std::string(8188, 'x') << "--hbp-update" << std::string(8200, 'x') << "HBP-UPDATE-1";
    assert(hbp::receiverSupportsHandoff(receiver)); // marker straddles chunk boundary
    if (argc == 3) assert(!hbp::receiverSupportsHandoff(argv[2])); // real standalone release
    assert(hbp::uniqueSelection(0, [](size_t) { return true; }) == 0);
    assert(hbp::uniqueSelection(3, [](size_t) { return false; }) == 3);
    assert(hbp::uniqueSelection(3, [](size_t i) { return i == 1; }) == 1);
    assert(hbp::uniqueSelection(3, [](size_t i) { return i != 1; }) == 3);
    const std::vector<std::string> bundle{"010042000a986000", "010008900705c000"};
    const std::vector<std::string> fifa{"01001c8016b4e000"};
    assert(hbp::matchedCatalogueApp(bundle, bundle[1], "Game [010008900705c800] [v65536].nsp", 5) == bundle[1]);
    assert(hbp::matchedCatalogueApp(bundle, bundle[0], "Game [010008900705c800] [v65536].nsp", 5).empty());
    assert(hbp::matchedCatalogueApp(bundle, {}, "Game [010008900705c800] [v65536].nsp", 5) == bundle[1]);
    assert(hbp::matchedCatalogueApp(fifa, {}, "Game [01001c8016b4e800] [v196608].nsz", 5) == fifa[0]);
    assert(hbp::matchedCatalogueApp(fifa, {}, "Game [01001c8016b4e000] [v196608].nsz", 5).empty());
    constexpr auto app = "010059c002ac2000";
    constexpr auto path = "nested/Test [010059C002AC2800] [v65536].NSP";
    const auto patch = candidate(app, path, 3);
    assert(patch && patch->app_id == app && patch->payload == "update.nsp");
    assert(patch->version == 65536 && patch->size == 3);
    auto compressed = candidate(app, "Test [010059c002ac2800] [v4294967295].nsz", 3);
    assert(compressed && compressed->payload == "update.nsz" && compressed->version == UINT32_MAX);
    assert(!candidate(app, "Test [010059c002ac2800] [v4294967296].nsp", 3));
    assert(!candidate(app, "Test [010059c002ac2800] [v65536beta].nsp", 3));
    assert(!candidate(app, "Test [010059c002ac2800] [v0].nsp", 3));
    assert(!candidate(app, "Test [010059c002ac2800] [v65536] [v131072].nsp", 3));
    assert(!candidate(app, "Test [010059c002ac2800] [010059c002ac2800] [v65536].nsp", 3));
    assert(!candidate(app, "Test [010059c002ac2800] [010059c002ac2001] [v65536].nsp", 3));
    assert(!candidate(app, "Test [010059c002ac2800] [v65536].xci", 3));
    assert(!candidate(app, "Test [010059c002ac2001] [v65536].nsp", 3)); // DLC
    assert(!candidate(app, "Test [010059c002ac2000] [v65536].nsp", 3)); // base
    assert(!candidate(app, "[010059c002ac2800]/Test [v65536].nsp", 3)); // directory tag
    assert(!candidate("", path, 3));
    assert(!candidate("010059c002ac2800", path, 3));
    assert(!candidate("010059c002ac4000", path, 3));
    assert(!candidate(app, path, 0));
    assert(!hbp::lowerHex("../not-a-token", 32));
    assert(!hbp::lowerHex("0000000000000000000000000000000C", 32));

    constexpr auto sha = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    constexpr auto given = "HBP-UPDATE-1\n010059c002ac2000\n65536\n3\nupdate.nsp\n"
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n";
    assert(hbp::manifest(*patch, sha) == given);
    assert(hbp::manifest(*patch, "invalid").empty());
    auto bad = *patch;
    bad.payload = "../update.nsp";
    assert(hbp::manifest(bad, sha).empty());

    const auto job = fs::path(argv[1]) / "0123456789abcdef0123456789abcdef";
    assert(fs::create_directory(job));
    auto notCancelled = [] { return false; };
    auto ready = job / "request.txt";
    auto payload = job / "update.nsp";
    assert(!hbp::publish(job, *patch, notCancelled));
    assert(!fs::exists(ready));
    std::ofstream(payload, std::ios::binary) << "ab";
    assert(!hbp::publish(job, *patch, notCancelled));
    assert(!fs::exists(ready));
    std::ofstream(payload, std::ios::binary) << "abc";
    assert(!hbp::publish(job, *patch, [] { return true; }));
    assert(!fs::exists(ready));
    assert(hbp::publish(job, *patch, notCancelled));
    std::ifstream in(ready, std::ios::binary);
    assert(std::string(std::istreambuf_iterator<char>(in), {}) == given);
    assert(!fs::exists(job / "request.txt.part"));
    assert(!hbp::publish(job, *patch, notCancelled)); // never overwrite a ready job
    std::cout << "hacBrewPackLZ producer contract: all checks passed\n";
}
