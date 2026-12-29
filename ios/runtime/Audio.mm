// SPDX-License-Identifier: GPL-2.0-or-later
// AudioQueue owns the output buffers. No microphone is opened.
#import <AVFAudio/AVFAudio.h>
#import <AudioToolbox/AudioToolbox.h>
#include "AppleAudio.h"
#include <cstring>

namespace {
struct Speaker {
    AudioQueueRef queue = nullptr;
    N98AudioStream stream{};

    static void Fill(void *owner, AudioQueueRef output, AudioQueueBufferRef block) {
        const auto &s = static_cast<Speaker *>(owner)->stream;
        if (!s.pull(s.context, static_cast<short *>(block->mAudioData), s.period)) return;
        block->mAudioDataByteSize = s.period * s.channels * sizeof(short);
        AudioQueueEnqueueBuffer(output, block, 0, nullptr);
    }

    static bool Start(void *owner, N98AudioStream stream) {
        auto &self = *static_cast<Speaker *>(owner);
        // Ambient mixes with the user's other audio and honors silent mode.
        if (![AVAudioSession.sharedInstance setCategory:AVAudioSessionCategoryAmbient error:nil]) return false;
        self.stream = stream;
        AudioStreamBasicDescription pcm{};
        pcm.mSampleRate = stream.rate;
        pcm.mFormatID = kAudioFormatLinearPCM;
        pcm.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
        pcm.mBytesPerPacket = pcm.mBytesPerFrame = stream.channels * sizeof(short);
        pcm.mFramesPerPacket = 1;
        pcm.mChannelsPerFrame = stream.channels;
        pcm.mBitsPerChannel = 16;
        if (AudioQueueNewOutput(&pcm, Fill, owner, nullptr, nullptr, 0, &self.queue) != noErr) return false;
        const UInt32 size = stream.period * pcm.mBytesPerFrame;
        for (unsigned i = 0; i < stream.buffers; ++i) {
            AudioQueueBufferRef block = nullptr;
            if (AudioQueueAllocateBuffer(self.queue, size, &block) != noErr) return false;
            std::memset(block->mAudioData, 0, size);
            block->mAudioDataByteSize = size;
            if (AudioQueueEnqueueBuffer(self.queue, block, 0, nullptr) != noErr) return false;
        }
        return AudioQueueStart(self.queue, nullptr) == noErr;
    }

    static void Stop(void *owner) {
        auto &self = *static_cast<Speaker *>(owner);
        if (self.queue) AudioQueueDispose(self.queue, true);
        self.queue = nullptr;
    }

    static void Pause(void *owner, bool paused) {
        const auto queue = static_cast<Speaker *>(owner)->queue;
        if (paused) AudioQueuePause(queue);
        else AudioQueueStart(queue, nullptr);
    }
} speaker;
} // namespace

N98AudioBackend n98_apple_audio() {
    return {&speaker, 512, 3, Speaker::Start, Speaker::Stop, Speaker::Pause};
}
