// SPDX-License-Identifier: GPL-2.0-or-later
// The same PCM mixer that drives waveOut, DirectSound and the DOS box on
// desktop. AudioQueue owns the output buffers. No microphone is opened.
#import <AVFAudio/AVFAudio.h>
#import <AudioToolbox/AudioToolbox.h>
#include "sound.h"
#include "Mobile.h"
#include <atomic>
#include <cstring>
#include <mutex>

namespace {
constexpr UInt32 frames = 512;
constexpr UInt32 frameBytes = Sound::OutputChannels * sizeof(short);

struct Speaker {
    std::recursive_mutex mutex;
    AudioQueueRef queue = nullptr;
    std::atomic<bool> stopping{false};
    std::atomic<unsigned> callbacks{0};

    static void Fill(void *owner, AudioQueueRef output, AudioQueueBufferRef block) {
        auto &self = *static_cast<Speaker *>(owner);
        if (self.stopping.load()) return;
        if (self.mutex.try_lock()) {
            Sound::Shared().Render(static_cast<short *>(block->mAudioData), frames);
            self.mutex.unlock();
            ++self.callbacks;
        } else {
            // Never make an audio callback wait for the Windows thread.
            std::memset(block->mAudioData, 0, frames * frameBytes);
        }
        block->mAudioDataByteSize = frames * frameBytes;
        if (!self.stopping.load()) AudioQueueEnqueueBuffer(output, block, 0, nullptr);
    }

    void Stop() {
        if (!queue) return;
        stopping = true;
        AudioQueueDispose(queue, true);
        queue = nullptr;
    }

    bool Start() {
        if (queue) return true;
        // Ambient mixes with the user's other audio and honors silent mode.
        if (![AVAudioSession.sharedInstance setCategory:AVAudioSessionCategoryAmbient error:nil]) return false;
        AudioStreamBasicDescription pcm{};
        pcm.mSampleRate = Sound::OutputRate;
        pcm.mFormatID = kAudioFormatLinearPCM;
        pcm.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
        pcm.mBytesPerPacket = pcm.mBytesPerFrame = frameBytes;
        pcm.mFramesPerPacket = 1;
        pcm.mChannelsPerFrame = Sound::OutputChannels;
        pcm.mBitsPerChannel = 16;
        stopping = false;
        if (AudioQueueNewOutput(&pcm, Fill, this, nullptr, nullptr, 0, &queue) != noErr) return false;
        for (unsigned i = 0; i < 3; ++i) {
            AudioQueueBufferRef block = nullptr;
            if (AudioQueueAllocateBuffer(queue, frames * frameBytes, &block) != noErr) {
                Stop();
                return false;
            }
            std::memset(block->mAudioData, 0, frames * frameBytes);
            block->mAudioDataByteSize = frames * frameBytes;
            if (AudioQueueEnqueueBuffer(queue, block, 0, nullptr) != noErr) {
                Stop();
                return false;
            }
        }
        if (AudioQueueStart(queue, nullptr) == noErr) return true;
        Stop();
        return false;
    }
} speaker;
} // namespace

void InstallMobileAudio() {
    Sound::Output device;
    device.owner = &speaker;
    device.Start = [](void *) { return speaker.Start(); };
    device.Stop = [](void *) { speaker.Stop(); };
    device.Lock = [](void *) { speaker.mutex.lock(); };
    device.Unlock = [](void *) { speaker.mutex.unlock(); };
    device.block = frames;
    Sound::SetOutput(device);
}

void PauseMobileAudio(bool paused) {
    if (!speaker.queue) return;
    if (paused) AudioQueuePause(speaker.queue);
    else AudioQueueStart(speaker.queue, nullptr);
}

#if TARGET_OS_SIMULATOR || defined(NEO98_DEVICE_TESTING)
int neo98_test_audio() {
    return Sound::Shared().StartOutput() ? int(speaker.callbacks.load()) : -1;
}
#endif
