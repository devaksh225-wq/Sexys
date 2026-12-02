#pragma once
#include <vector>
#include <mutex>
#include <atomic>
#include <chrono>
#include "player.hpp"
#include "math.hpp"

namespace data {
    void update();
    void thread_start();
    void thread_stop();

    extern std::vector<PlayerData> players;
    extern std::mutex              players_mutex;
    extern std::atomic<uint64_t>   localPlayerAddr;
    extern std::atomic<bool>       inMatch;
    extern matrix                  viewMatrix;
    // Published with players under players_mutex; touch control must not combine
    // a newer camera matrix with an older target list.
    struct TouchFrame {
        matrix view{};
        std::chrono::steady_clock::time_point sampled{};
        uint64_t sequence=0;
    };
    extern TouchFrame touchFrame;
    
    extern std::atomic<int>        player_count;   // ✅ ADDED
    // Monotonic ms at the last successful publish of `players`. ESP uses it
    // to refuse to draw a list the scan thread has stopped refreshing --
    // the clear() paths below only cover the scan deciding there is nothing
    // to show, not the scan itself stalling, and a frozen list drawn over a
    // live match is exactly what "ESP is not stable" looks like.
    extern std::atomic<uint64_t>   players_published_ms;
    // Address the view matrix lives at (IntPtrCam + Offsets::Matrix), published
    // so the RENDER thread can re-read the matrix itself every frame instead of
    // drawing with whatever the scan thread last sampled. Same role as INX's
    // EspBuffer::camIC. 0 means not resolved yet.
    extern std::atomic<uint64_t>   cameraMatrixBase;
}
