// plays the map's own .wav and .mp3 files
#pragma once
#include <windows.h>
#include <xaudio2.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <shlwapi.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "formats.h"

namespace snd {
struct Clip {
    std::vector<uint8_t> format, data;  // WAVEFORMATEX and what comes after it
    bool loops = false;
};

inline bool Wave(const src::Bytes& b, Clip& c, bool& packed) {
    try {
        const src::View v(b);
        if (b.size() < 12 || v.at<uint32_t>(0) != 0x46464952) return false;
        for (size_t o = 12; o + 8 <= b.size();) {
            const uint32_t id = v.at<uint32_t>(o);
            const size_t n = std::min<size_t>(v.at<uint32_t>(o + 4), b.size() - o - 8);
            const uint8_t* p = b.data() + o + 8;
            if (id == 0x20746d66 && n >= 16) {
                c.format.assign(p, p + n);
                if (c.format.size() < sizeof(WAVEFORMATEX)) c.format.resize(sizeof(WAVEFORMATEX));
            } else if (id == 0x61746164)
                c.data.assign(p, p + n);
            else if (id == 0x20657563 || id == 0x6c706d73)  // cue and smpl: where it starts over
                c.loops |= n >= 4 && v.at<uint32_t>(o + 8 + (id == 0x6c706d73 && n >= 32 ? 28 : 0)) > 0;
            o += 8 + n + (n & 1);
        }
        if (c.format.empty() || c.data.empty()) return false;
        auto& f = *reinterpret_cast<WAVEFORMATEX*>(c.format.data());
        if (!f.nChannels || f.nChannels > 2 || !f.nBlockAlign || f.nSamplesPerSec < 1000 || f.nSamplesPerSec > 200000)
            return false;
        packed = f.wFormatTag != WAVE_FORMAT_PCM && f.wFormatTag != WAVE_FORMAT_ADPCM;
        if (f.wFormatTag == WAVE_FORMAT_ADPCM && c.format.size() < 50) return false;
        if (f.wFormatTag == WAVE_FORMAT_PCM) f.cbSize = 0;
        c.data.resize(c.data.size() / f.nBlockAlign * f.nBlockAlign);
        return !c.data.empty();
    } catch (const std::exception&) {
        return false;
    }
}

// everything xaudio can't read goes through windows' own decoder
inline bool Unpack(const src::Bytes& b, Clip& c) {
    static const HMODULE plat = LoadLibraryW(L"mfplat.dll"), rw = LoadLibraryW(L"mfreadwrite.dll");
    if (!plat || !rw) return false;
    static const auto start = reinterpret_cast<decltype(&MFStartup)>(GetProcAddress(plat, "MFStartup"));
    static const auto type = reinterpret_cast<decltype(&MFCreateMediaType)>(GetProcAddress(plat, "MFCreateMediaType"));
    static const auto stream =
        reinterpret_cast<decltype(&MFCreateMFByteStreamOnStream)>(GetProcAddress(plat, "MFCreateMFByteStreamOnStream"));
    static const auto reader = reinterpret_cast<decltype(&MFCreateSourceReaderFromByteStream)>(
        GetProcAddress(rw, "MFCreateSourceReaderFromByteStream"));
    if (!start || !type || !stream || !reader || FAILED(start(MF_VERSION, MFSTARTUP_LITE))) return false;
    IStream* s = SHCreateMemStream(b.data(), UINT(b.size()));
    IMFByteStream* bs = nullptr;
    IMFSourceReader* r = nullptr;
    IMFMediaType* t = nullptr;
    bool ok = s && SUCCEEDED(stream(s, &bs)) && SUCCEEDED(reader(bs, nullptr, &r)) && SUCCEEDED(type(&t)) &&
              SUCCEEDED(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) &&
              SUCCEEDED(t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM)) &&
              SUCCEEDED(t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
    constexpr DWORD first = DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    ok = ok && SUCCEEDED(r->SetCurrentMediaType(first, nullptr, t));
    IMFMediaType* got = nullptr;
    UINT32 rate = 0, ch = 0;
    ok = ok && SUCCEEDED(r->GetCurrentMediaType(first, &got)) &&
         SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) &&
         SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch)) && ch >= 1 && ch <= 2;
    c.data.clear();
    while (ok && c.data.size() < size_t(120) << 20) {
        DWORD flags = 0;
        IMFSample* one = nullptr;
        if (FAILED(r->ReadSample(first, 0, nullptr, &flags, nullptr, &one))) break;
        IMFMediaBuffer* m = nullptr;
        if (one && SUCCEEDED(one->ConvertToContiguousBuffer(&m))) {
            BYTE* p = nullptr;
            DWORD n = 0;
            if (SUCCEEDED(m->Lock(&p, nullptr, &n))) {
                c.data.insert(c.data.end(), p, p + n);
                m->Unlock();
            }
            m->Release();
        }
        if (one) one->Release();
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    for (IUnknown* u : std::initializer_list<IUnknown*>{got, t, r, bs, s})
        if (u) u->Release();
    if (!ok || c.data.empty()) return false;
    WAVEFORMATEX f{WAVE_FORMAT_PCM, WORD(ch), rate, rate * ch * 2, WORD(ch * 2), 16, 0};
    c.format.assign(reinterpret_cast<uint8_t*>(&f), reinterpret_cast<uint8_t*>(&f) + sizeof f);
    return true;
}

inline std::shared_ptr<Clip> Read(const src::Bytes& b) {
    auto c = std::make_shared<Clip>();
    bool packed = false;
    const bool wav = Wave(b, *c, packed);
    if ((!wav || packed) && !Unpack(b, *c)) return nullptr;
    return c;
}

class Mixer {
public:
    ~Mixer() {
        Clear();
        if (x_) x_->Release();
    }

    // key: another sound with the same one stops first. loud 0..1, pan -1..1
    void Play(int key, const std::string& name, const src::Bytes& file, float loud, float pan, bool once) {
        Stop(key);
        if (!Open() || live_.size() > 60) return;
        Voice v;
        v.name = name;
        v.loud = loud;
        v.pan = pan;
        v.once = once;
        if (const auto it = clips_.find(name); it != clips_.end())
            v.clip = it->second;
        else {
            v.clip = std::make_shared<Slot>();
            clips_[name] = v.clip;
            std::thread([slot = v.clip, b = file] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                slot->clip = Read(b);
                slot->ready = true;
                CoUninitialize();
            }).detach();
        }
        live_[key] = std::move(v);
    }

    void Set(int key, float loud, float pan) {
        if (const auto it = live_.find(key); it != live_.end()) {
            it->second.loud = loud;
            it->second.pan = pan;
        }
    }

    bool Has(int key) const { return live_.count(key) > 0; }

    void Stop(int key) {
        if (const auto it = live_.find(key); it != live_.end()) {
            if (it->second.voice) it->second.voice->DestroyVoice();
            live_.erase(it);
        }
    }

    void Clear() {
        while (!live_.empty()) Stop(live_.begin()->first);
        clips_.clear();
    }

    // often. starts what finished loading and drops what ended
    void Tick(float all) {
        std::vector<int> gone;
        for (auto& [key, v] : live_) {
            if (!v.clip->ready) continue;
            const auto& c = v.clip->clip;
            if (!v.voice) {
                const auto* f = c ? reinterpret_cast<const WAVEFORMATEX*>(c->format.data()) : nullptr;
                if (!c || FAILED(x_->CreateSourceVoice(&v.voice, f))) {
                    v.voice = nullptr;
                    gone.push_back(key);
                    continue;
                }
                v.channels = f->nChannels;
                XAUDIO2_BUFFER b{};
                b.Flags = XAUDIO2_END_OF_STREAM;
                b.AudioBytes = UINT32(c->data.size());
                b.pAudioData = c->data.data();
                b.LoopCount = c->loops && !v.once ? XAUDIO2_LOOP_INFINITE : 0;
                if (FAILED(v.voice->SubmitSourceBuffer(&b))) {
                    gone.push_back(key);
                    continue;
                }
                Level(v, all);
                v.voice->Start();
                ++started;
                continue;
            }
            XAUDIO2_VOICE_STATE s{};
            v.voice->GetState(&s);
            if (!s.BuffersQueued)
                gone.push_back(key);
            else
                Level(v, all);
        }
        for (int k : gone) Stop(k);
    }

    int started = 0;

private:
    struct Slot {
        std::atomic<bool> ready{false};
        std::shared_ptr<Clip> clip;
    };

    struct Voice {
        std::string name;
        std::shared_ptr<Slot> clip;
        IXAudio2SourceVoice* voice = nullptr;
        float loud = 0, pan = 0;
        int channels = 1;
        bool once = false;
    };

    bool Open() {
        if (x_ || tried_) return x_ != nullptr;
        tried_ = true;
        const HMODULE lib = LoadLibraryW(L"xaudio2_9.dll");
        const auto make = lib ? reinterpret_cast<HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR)>(
                                    GetProcAddress(lib, "XAudio2Create"))
                              : nullptr;
        if (!make || FAILED(make(&x_, 0, XAUDIO2_DEFAULT_PROCESSOR))) return x_ = nullptr, false;
        if (FAILED(x_->CreateMasteringVoice(&out_))) {
            x_->Release();
            return x_ = nullptr, false;
        }
        XAUDIO2_VOICE_DETAILS d{};
        out_->GetVoiceDetails(&d);
        outs_ = d.InputChannels;
        return true;
    }

    void Level(Voice& v, float all) {
        v.voice->SetVolume(std::clamp(v.loud * all, 0.f, 1.f));
        if (outs_ < 2 || outs_ > 8) return;
        float m[16]{};
        const float l = std::sqrt(0.5f * (1 - v.pan)) * 1.2f, r = std::sqrt(0.5f * (1 + v.pan)) * 1.2f;
        for (int c = 0; c < v.channels; ++c) {
            m[0 * v.channels + c] = v.channels == 1 ? l : c == 0 ? l : 0;
            m[1 * v.channels + c] = v.channels == 1 ? r : c == 1 ? r : 0;
        }
        v.voice->SetOutputMatrix(out_, v.channels, outs_, m);
    }

    IXAudio2* x_ = nullptr;
    IXAudio2MasteringVoice* out_ = nullptr;
    UINT32 outs_ = 2;
    bool tried_ = false;
    std::map<int, Voice> live_;
    std::map<std::string, std::shared_ptr<Slot>> clips_;
};
}  // namespace snd
