// main.cpp - entry point.
//   papertrail              interactive prompt (keyboard)
//   papertrail script.txt   runs the script, then behaves as if exit was typed
// On exit the allocation tracker prints its report; a leak exits non-zero.
#include <iostream>
#include <string>
#include "engine.h"
#include "tracker.h"

class StdinSource : public LineSource {
public:
    bool next(std::string& line) override { return (bool)std::getline(std::cin, line); }
    bool isScript() const override { return false; }
};

int main(int argc, char** argv) {
    trackerStart();
    int code = 0;
    {
        // A fuzz log replays in the fuzzer's own setup: B+ tree order 3 and
        // the checker on, in a fresh engine (see Engine::replayFuzz).
        bool fuzzLog = argc > 1 && Engine::isFuzzLog(argv[1]);
        Engine engine(std::cout, std::cout, fuzzLog ? BPLUS_FUZZ_ORDER : BPLUS_ORDER);
        if (fuzzLog) engine.setCheck(true);
        if (argc > 1) {
            std::string file = argv[1];
            engine.runFile(file);
            if (!engine.exitRequested()) engine.finishChecker();
        } else {
            StdinSource in;
            engine.runSource(in);
            if (!engine.exitRequested()) {
                std::cout << "\n";
                engine.finishChecker();
            }
        }
        code = engine.exitCode();
    }  // everything the engine owns is freed here
    unsigned long long made = trackerMade(), freed = trackerFreed();
    trackerStop();
    std::cout << "allocations: " << made << " made, " << freed << " freed, " << (made - freed)
              << " live\n";
    if (made != freed) {
        std::cout << "LEAK: " << (made - freed) << " live allocations\n";
        return 1;
    }
    return code;
}
