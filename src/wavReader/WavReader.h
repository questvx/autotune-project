//WavReader.h
#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <vector>

class WavReader
{
    private:
        std::vector<float> audioSamples; // Interleaved samples, frame-major
        unsigned int sampleRate = 0;
        unsigned int channels = 0;

    public:
        bool load(const std::filesystem::path& path);    
        // bool read(const std::filesystem::path& path);

        const std::vector<float>& getSamples() const;
        unsigned int getSampleRate() const;
        unsigned int getChannels() const;
}; 

class WavStreamReader
{
public:
        WavStreamReader();
        ~WavStreamReader();

        WavStreamReader(const WavStreamReader&) = delete;
        WavStreamReader& operator=(const WavStreamReader&) = delete;
        WavStreamReader(WavStreamReader&&) noexcept;
        WavStreamReader& operator=(WavStreamReader&&) noexcept;

        bool open(const std::filesystem::path& path);
        bool readFrames(float* interleavedDestination, size_t frameCapacity,
                        size_t& framesRead);
        bool seekToStart();
        void close();
        bool isOpen() const;
        unsigned int getSampleRate() const;
        unsigned int getChannels() const;
        size_t getTotalFrames() const;

private:
        struct Impl;
        std::unique_ptr<Impl> impl;
};