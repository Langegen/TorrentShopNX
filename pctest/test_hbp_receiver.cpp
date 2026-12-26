// Host test: link the actual Switch probe with a deterministic Borealis dispatcher.
#include "../source/download/hbp_receiver.hpp"
#include "../source/download/hbp_update_handoff.hpp"
#include <borealis/core/thread.hpp>
#include <cassert>
#include <iostream>
#include <utility>

namespace {
namespace fs = std::filesystem;
namespace hbp = download::hbp;
const auto ui = std::this_thread::get_id();
std::function<void()> worker, completion;

void dispatch() {
    assert(worker && !completion);
    std::thread(std::exchange(worker, {})).join();
    assert(completion);
    std::exchange(completion, {})();
}

void nro(bool valid, bool markers) {
    std::string data(102400, '\0');
    if (valid) data.replace(16, 4, "NRO0");
    if (markers) {
        data.replace(8190, 12, "--hbp-update");
        data.replace(32766, 12, "HBP-UPDATE-1");
    }
    std::ofstream file(hbp::receiver, std::ios::binary);
    file.write(data.data(), data.size());
    assert(file);
}

void expectOpen(const std::string& token, hbp::OpenResult expected) {
    int calls = 0;
    hbp::checkHandoffForOpen(token, [&](auto result) {
        assert(std::this_thread::get_id() == ui && result == expected);
        ++calls;
    });
    assert(calls == 0);
    dispatch();
    assert(calls == 1);
}
} // namespace

namespace brls {
void async(const std::function<void()>& task, bool) {
    assert(std::this_thread::get_id() == ui && !worker);
    worker = task;
}
void sync(const std::function<void()>& task) {
    assert(std::this_thread::get_id() != ui && !completion);
    completion = task;
}
} // namespace brls

int main(int argc, char** argv) {
    assert(argc == 3);
    fs::current_path(argv[1]); // empty, disposable directory
    assert(fs::create_directory("sdmc:"));
    assert(fs::create_directories(hbp::inbox));
    const bool available = std::string(argv[2]) == "present";
    int calls = 0;
    auto done = [&](bool ok) {
        assert(std::this_thread::get_id() == ui && ok == available);
        assert(hbp::receiverAvailable() == ok);
        ++calls;
    };
    assert(!hbp::receiverAvailable());
    hbp::whenReceiverChecked(done);
    hbp::whenReceiverChecked(done);
    assert(!hbp::receiverAvailable() && !calls);
    if (available) nro(true, true); // the check must not have run on registration
    dispatch();
    assert(calls == 2);
    nro(true, !available);
    hbp::whenReceiverChecked(done);
    assert(calls == 3 && !worker); // positive and negative cache hits

    using Result = hbp::OpenResult;
    const std::string token(32, 'a');
    const auto request = fs::path(hbp::inbox) / token / "request.txt";
    expectOpen("../invalid", Result::MissingRequest);
    expectOpen(token, Result::MissingRequest);
    fs::create_directory(request.parent_path());
    std::ofstream(request).close();
    expectOpen(token, Result::MissingRequest);
    std::ofstream(request) << "placeholder";
    const auto receipt = request.parent_path() / "request.done.txt";
    std::ofstream(receipt) << "done";
    expectOpen(token, Result::MissingRequest);
    fs::remove(receipt);
    nro(false, true);
    expectOpen(token, Result::Manual);
    nro(true, false);
    expectOpen(token, Result::Manual);
    nro(true, true);
    fs::resize_file(hbp::receiver, 16 * 1024 * 1024 + 1);
    expectOpen(token, Result::Manual);
    nro(true, true);
    expectOpen(token, Result::Ready);
    assert(hbp::receiverAvailable());
    fs::remove(hbp::receiver);
    expectOpen(token, Result::Manual);
    assert(!hbp::receiverAvailable());
    fs::rename(request, receipt);
    expectOpen(token, Result::MissingRequest);
    std::cout << "PASS " << argv[2] << ": async, coalescing, cache, open recheck, consumed request\n";
}
