#pragma once
// Offline 4x4 PNG thumbnail contact sheet builder and headless lossless A-B clip exporter.

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

struct MpvApi;

namespace video {

struct ContactSheetPlan {
    int cols = 4;
    int rows = 4;
    int tileW = 320;
    int tileH = 180;
    int gap = 12;
    int margin = 16;
    int headerH = 44;
    int canvasW = 0;
    int canvasH = 0;
    std::vector<double> timestamps;
};

inline ContactSheetPlan PlanContactSheet(double duration, int cols = 4, int rows = 4, int tileW = 320, int tileH = 180) {
    ContactSheetPlan plan;
    plan.cols = std::max(1, cols);
    plan.rows = std::max(1, rows);
    plan.tileW = std::max(64, tileW);
    plan.tileH = std::max(36, tileH);
    plan.canvasW = plan.margin * 2 + plan.cols * plan.tileW + (plan.cols - 1) * plan.gap;
    plan.canvasH = plan.margin * 2 + plan.headerH + plan.rows * plan.tileH + (plan.rows - 1) * plan.gap;
    if (!std::isfinite(duration) || duration <= 0.0) return plan;

    const int count = plan.cols * plan.rows;
    plan.timestamps.reserve(static_cast<size_t>(count));
    const double start = duration * 0.05;
    const double span = duration * 0.90;
    for (int i = 0; i < count; ++i) {
        const double t = count == 1 ? duration * 0.5 : start + span * static_cast<double>(i) / static_cast<double>(count - 1);
        plan.timestamps.push_back(std::clamp(t, 0.0, duration));
    }
    return plan;
}

bool GenerateContactSheet(const MpvApi& api, HMODULE mpvModule, const std::wstring& videoPath, double duration,
                          const std::wstring& outPngPath, const std::atomic<bool>* cancel = nullptr);

bool ExportAbClip(const MpvApi& api, const std::wstring& videoPath, double startSec, double endSec,
                  const std::wstring& outPath, const std::atomic<bool>* cancel = nullptr);

}  // namespace video
