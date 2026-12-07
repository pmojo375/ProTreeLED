#pragma once
#include <stdint.h>
namespace FrameMetrics {
struct Sample {
  uint32_t frames = 0;
  uint32_t renderUs = 0;
  uint32_t showUs = 0;
  uint32_t frameIntervalMs = 0;
  uint32_t peakRenderUs = 0;
  uint32_t overBudget = 0;
  void record(uint32_t render, uint32_t show, uint32_t elapsed, uint32_t budgetMs) {
    ++frames;
    renderUs = render;
    showUs = show;
    frameIntervalMs = elapsed;
    if (render > peakRenderUs) peakRenderUs = render;
    if (uint64_t(render) + show > uint64_t(budgetMs) * 1000u) ++overBudget;
  }
};
void record(uint32_t render, uint32_t show, uint32_t elapsed, uint32_t budgetMs);
Sample snapshot();
}
