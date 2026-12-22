// runtime/cpu_counters.cpp against a fake Perf module: what each phase is charged with, 32-bit counters
// that go round, the three sets in turn, the worker's own line, and refusals that leave the rest running.
#include "runtime/cpu_counters.cpp"

#include <cassert>
#include <map>
#include <string>
#include <vector>

namespace {
struct Thread {
    unsigned char selected[6] = {};
    bool running = false;
    SceUInt32 value[6] = {};
};
std::map<SceUID, Thread> threads;
std::vector<std::pair<std::string, std::string>> lines;
std::map<std::string, long long> numbers;
int workerThread = 0, moduleResult = 0, refuseSelect = 0, refuseRead = 0;
constexpr int Refused = -2147352573;

// n events of every selected kind, times its place in the set plus one, for a thread that counts.
void run(SceUID id, unsigned n) {
    Thread& t = threads[id];
    if (t.running)
        for (unsigned i = 0; i < 6; ++i) t.value[i] += n * (i + 1);
}
unsigned long long field(const std::string& text, const std::string& name) {
    const auto at = (" " + text).find(" " + name + "=");
    assert(at != std::string::npos);
    return std::stoull(text.substr(at + name.size() + 1));
}
unsigned long long now = 1000;
void phase(unsigned which, unsigned n, unsigned us) {
    const auto start = now;
    twv_vita_cpu_counters_phase(which, start, 0);
    run(0, n);
    now += us;
    twv_vita_cpu_counters_phase(which, start, now);
    run(0, 5); // between two phases: nobody's
    now += 7;
}
void frame() {
    run(77, 1000);
    phase(0, 100, 10);
    phase(1, 20, 3);
    phase(0, 100, 10);
    phase(1, 20, 3);
    phase(2, 300, 40);
}
}
int scePerfArmPmonReset(SceUID id) {
    if (refuseSelect == id + 1) return Refused;
    threads[id] = Thread{};
    for (auto& v : threads[id].value) v = 0xFFFFFF00u; // the counters go round within a window
    return 0;
}
int scePerfArmPmonSelectEvent(SceUID id, SceUInt32 counter, SceUInt8 code) {
    assert(counter < 6 && !threads[id].running);
    threads[id].selected[counter] = code;
    return 0;
}
int scePerfArmPmonStart(SceUID id) {
    threads[id].running = true;
    return 0;
}
int scePerfArmPmonStop(SceUID id) {
    threads[id].running = false;
    return 0;
}
int scePerfArmPmonGetCounterValue(SceUID id, SceUInt32 counter, SceUInt32* value) {
    if (refuseRead == id + 1) return Refused;
    *value = threads[id].value[counter];
    return 0;
}
int sceSysmoduleLoadModule(SceSysmoduleModuleId id) {
    assert(id == SCE_SYSMODULE_PERF);
    return moduleResult;
}
int twv_vita_gx_worker_thread(void) { return workerThread; }
namespace twv::vita {
void telemetryEvent(const char* name, long long value) { numbers[name] = value; }
void telemetryText(const char* name, const char* text) { lines.emplace_back(name, text); }
}

int main() {
    moduleResult = Refused;
    assert(twv_vita_cpu_counters_start() == Refused && !twv_vita_cpu_counters_on);
    assert(numbers.at("cpu_counters_module_result") == Refused && threads.empty());
    moduleResult = 0;
    refuseSelect = 1;
    assert(twv_vita_cpu_counters_start() == Refused && !twv_vita_cpu_counters_on);
    refuseSelect = 0;
    assert(twv_vita_cpu_counters_start() == 0 && twv_vita_cpu_counters_on);

    // No worker yet, then one from frame 11 on: its first frame only starts its counters.
    for (int i = 0; i < 10; ++i) frame();
    workerThread = 77;
    for (int i = 10; i < 150; ++i) frame();
    assert(lines.size() == 4);
    const char* names[4] = {"cpu_counters_execute", "cpu_counters_draw", "cpu_counters_painter", "cpu_counters_gx_worker"};
    const unsigned per[4] = {200, 40, 300, 1000}, us[4] = {20, 6, 40, 101}, calls[4] = {300, 300, 150, 139};
    for (unsigned p = 0; p < 4; ++p) {
        const auto& [name, text] = lines[p];
        assert(name == names[p]);
        const unsigned n = p == 3 ? 139 : 150;
        assert(field(text, "set") == 0 && field(text, "frames") == 150 && field(text, "calls") == calls[p]);
        assert(field(text, "us") == us[p] * n);
        for (unsigned i = 0; i < 6; ++i) assert(field(text, events[0][i].name) == 1ull * per[p] * n * (i + 1));
    }
    // The other two sets, then the first again.
    for (unsigned round = 1; round < 7; ++round) {
        lines.clear();
        for (unsigned i = 0; i < 6; ++i) assert(threads[0].selected[i] == events[round % 3][i].code);
        for (int i = 0; i < 150; ++i) frame();
        assert(lines.size() == 4 && field(lines[0].second, "set") == round % 3);
        for (unsigned p = 0; p < 4; ++p) {
            const unsigned n = p == 3 ? 149 : 150;
            assert(lines[p].second.size() < 255);
            for (unsigned i = 0; i < 6; ++i)
                assert(field(lines[p].second, events[round % 3][i].name) == 1ull * per[p] * n * (i + 1));
        }
    }
    // A phase inside another is the outer one's; an end without its beginning is nobody's.
    lines.clear();
    twv_vita_cpu_counters_phase(1, 5, 9);
    twv_vita_cpu_counters_phase(0, now, 0);
    run(0, 10);
    twv_vita_cpu_counters_phase(1, now, 0);
    run(0, 10);
    twv_vita_cpu_counters_phase(1, now, now + 4);
    run(0, 10);
    twv_vita_cpu_counters_phase(0, now, now + 9);
    twv_vita_cpu_counters_phase(9, now, 0);
    assert(sums[0].events[0] == 30 && sums[0].us == 9 && sums[0].calls == 1 && !sums[1].calls && !open);
    // The worker's counters refused: the main thread goes on without it.
    refuseRead = 78;
    for (int i = 0; i < 150; ++i) frame();
    assert(workerRefused && numbers.at("cpu_counters_worker_result") == Refused && lines.size() == 3);
    // Its own refused: everything stops, once.
    refuseRead = 1;
    frame();
    assert(!twv_vita_cpu_counters_on && numbers.at("cpu_counters_read_result") == Refused && !threads[0].running);
    std::puts("cpu_counters_test: phases, wrap, three sets, worker and refusals ok");
}
