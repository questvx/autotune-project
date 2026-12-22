#pragma once

#include <vector>

class PSOLAProcessor
{
public:
    static std::vector<float> process(
        const std::vector<float>& samples,
        const std::vector<int>& pitchMarks,
        float pitchRatio,
        int period
    );
    static bool processRealtime(
        const std::vector<float>& samples,
        const std::vector<int>& pitchMarks,
        float pitchRatio,
        int period,
        std::vector<float>& output,
        std::vector<int>& analysisMarks,
        std::vector<float>& paddedOutput,
        std::vector<float>& windowSum,
        std::vector<float>& grainScratch,
        std::vector<float>& sourceGrainScratch
    );
};