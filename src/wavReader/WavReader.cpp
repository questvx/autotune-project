// WavReader.cpp
#include "WavReader.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <utility>

#define DR_WAV_IMPLEMENTATION
#include "../../external/dr_wav.h"

using namespace std;

//------------ Load WAV file ------------

bool WavReader::load(const filesystem::path &path)
{
    audioSamples.clear();
    sampleRate = 0;
    channels = 0;

    // Print the current working directory for debugging purposes
    // cout << "Current path(wav reader): "
    //      << filesystem::current_path()
    //      << "\n";

    // Check if the file exists
    if (!filesystem::exists(path))
    {
        cerr << "Error: File does not exist." << endl;
        return false;
    }

    // Load the WAV file using dr_wav
    drwav wav{};
    if (!drwav_init_file(&wav, path.string().c_str(), nullptr))
    {
        cerr << "Error: Failed to load WAV file." << endl;
        return false;
    }
    if (wav.channels != 1 && wav.channels != 2)
    {
        std::cerr << "Error: Only mono and stereo WAV files are supported.\n";
        drwav_uninit(&wav);
        return false;
    }

    // Variables
    const drwav_uint64 totalFrames = wav.totalPCMFrameCount;
    if (totalFrames >
        static_cast<drwav_uint64>(
            std::numeric_limits<size_t>::max() / wav.channels))
    {
        std::cerr << "Error: WAV dimensions exceed supported memory size.\n";
        drwav_uninit(&wav);
        return false;
    }
    const unsigned int loadedSampleRate = wav.sampleRate;
    const unsigned int loadedChannels = wav.channels;

    // Resize the audioSamples vector to hold all the audio samples
    audioSamples.resize(
        static_cast<size_t>(totalFrames) * wav.channels);
    // Read the audio samples into the vector
    const drwav_uint64 framesRead = drwav_read_pcm_frames_f32(
        &wav,
        totalFrames,
        audioSamples.data());

    drwav_uninit(&wav);

    // Check if all frames were read successfully
    if (framesRead != totalFrames)
    {
        std::cerr << "Error: Failed to read all samples.\n";
        audioSamples.clear();
        return false;
    }

    sampleRate = loadedSampleRate;
    channels = loadedChannels;

    cout << "\n--- WavReader ---" << endl;
    cout << "Sample Rate (frames/second): " << sampleRate << endl;
    cout << "Channels: " << channels << endl;
    cout << "First 10 samples of the first channel: ";
    const size_t framesToPrint = std::min<size_t>(10, totalFrames);
    for (size_t i = 0; i < framesToPrint; i++)
    {
        std::cout << i << ": "
                  << audioSamples[i * channels] << "\n";
    }


    return true;
}

//------------ Getters ------------
unsigned int WavReader::getSampleRate() const
{
    return sampleRate;
}

unsigned int WavReader::getChannels() const
{
    return channels;
}

const std::vector<float> &WavReader::getSamples() const
{
    return audioSamples;
}

struct WavStreamReader::Impl
{
    ~Impl()
    {
        close();
    }

    void close()
    {
        if (opened)
            drwav_uninit(&wav);
        wav = {};
        opened = false;
        sampleRate = 0;
        channels = 0;
        totalFrames = 0;
    }

    drwav wav{};
    bool opened = false;
    unsigned int sampleRate = 0;
    unsigned int channels = 0;
    size_t totalFrames = 0;
};

WavStreamReader::WavStreamReader()
    : impl(std::make_unique<Impl>())
{
}

WavStreamReader::~WavStreamReader() = default;

WavStreamReader::WavStreamReader(WavStreamReader&&) noexcept = default;

WavStreamReader& WavStreamReader::operator=(
    WavStreamReader&&) noexcept = default;

bool WavStreamReader::open(const std::filesystem::path& path)
{
    if (impl == nullptr)
        impl = std::make_unique<Impl>();
    impl->close();

    if (!drwav_init_file(&impl->wav, path.string().c_str(), nullptr))
        return false;

    if ((impl->wav.channels != 1 && impl->wav.channels != 2) ||
        impl->wav.totalPCMFrameCount >
            static_cast<drwav_uint64>(
                std::numeric_limits<size_t>::max()))
    {
        drwav_uninit(&impl->wav);
        impl->wav = {};
        return false;
    }

    impl->opened = true;
    impl->sampleRate = impl->wav.sampleRate;
    impl->channels = impl->wav.channels;
    impl->totalFrames =
        static_cast<size_t>(impl->wav.totalPCMFrameCount);
    return true;
}

bool WavStreamReader::readFrames(
    float* interleavedDestination,
    size_t frameCapacity,
    size_t& framesRead)
{
    framesRead = 0;
    if (impl == nullptr || !impl->opened ||
        (frameCapacity > 0 && interleavedDestination == nullptr) ||
        frameCapacity >
            static_cast<size_t>(
                std::numeric_limits<drwav_uint64>::max()))
    {
        return false;
    }

    if (frameCapacity == 0)
        return true;

    const drwav_uint64 count = drwav_read_pcm_frames_f32(
        &impl->wav,
        static_cast<drwav_uint64>(frameCapacity),
        interleavedDestination);
    if (count > static_cast<drwav_uint64>(
            std::numeric_limits<size_t>::max()))
    {
        return false;
    }
    framesRead = static_cast<size_t>(count);
    return true;
}

bool WavStreamReader::seekToStart()
{
    return impl != nullptr &&
        impl->opened &&
        drwav_seek_to_pcm_frame(&impl->wav, 0);
}

void WavStreamReader::close()
{
    if (impl != nullptr)
        impl->close();
}

bool WavStreamReader::isOpen() const
{
    return impl != nullptr && impl->opened;
}

unsigned int WavStreamReader::getSampleRate() const
{
    return impl != nullptr ? impl->sampleRate : 0;
}

unsigned int WavStreamReader::getChannels() const
{
    return impl != nullptr ? impl->channels : 0;
}

size_t WavStreamReader::getTotalFrames() const
{
    return impl != nullptr ? impl->totalFrames : 0;
}