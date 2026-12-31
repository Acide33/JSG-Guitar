// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    JSG Guitar — accès aux pilotes ASIO (Windows).

    Interface écrite pour JSG Guitar à partir de la description publique d'ASIO
    (pas de code du kit Steinberg). ASIO est une marque de Steinberg Media Technologies GmbH.

    Les pilotes ASIO sont des objets COM « appartement » : ils sont créés et appelés dans un
    fil à eux (STA, avec sa boucle de messages). Le son arrive par bufferSwitch, appelé par le
    pilote dans son propre fil, avec des tampons de taille fixe.

    createAudioBackend() renvoie ici une carte son « double » : WASAPI (wasapi.cpp) ou ASIO,
    selon AudioConfig::asio.
*/

#include <windows.h>
#include <objbase.h>

#include "audio_backend.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>

namespace jsg
{

std::unique_ptr<AudioBackend> createWasapiBackend();

namespace asio
{
    using Bool = long;
    using Error = long;
    using SampleRate = double;

    enum : long
    {
        OK = 0, Success = 0x3f4847a0, NotPresent = -1000, HWMalfunction = -999, InvalidParameter = -998,
        InvalidMode = -997, SPNotAdvancing = -996, NoClock = -995, NoMemory = -994
    };

    enum : long
    {
        Int16MSB = 0, Int24MSB = 1, Int32MSB = 2, Float32MSB = 3, Float64MSB = 4,
        Int32MSB16 = 8, Int32MSB18 = 9, Int32MSB20 = 10, Int32MSB24 = 11,
        Int16LSB = 16, Int24LSB = 17, Int32LSB = 18, Float32LSB = 19, Float64LSB = 20,
        Int32LSB16 = 24, Int32LSB18 = 25, Int32LSB20 = 26, Int32LSB24 = 27
    };

    enum : long
    {
        SelectorSupported = 1, EngineVersion = 2, ResetRequest = 3, BufferSizeChange = 4, ResyncRequest = 5,
        LatenciesChanged = 6, SupportsTimeInfo = 7, SupportsTimeCode = 8, Overload = 15
    };

    struct Samples { unsigned long hi, lo; };
    struct TimeStamp { unsigned long hi, lo; };
    struct ClockSource { long index; long associatedChannel; long associatedGroup; Bool isCurrentSource; char name[32]; };
    struct ChannelInfo { long channel; Bool isInput; Bool isActive; long channelGroup; long type; char name[32]; };
    struct BufferInfo { Bool isInput; long channelNum; void* buffers[2]; };
    struct Time;   // jamais lu : on le rend tel quel

    struct Callbacks
    {
        void (*bufferSwitch) (long doubleBufferIndex, Bool directProcess);
        void (*sampleRateDidChange) (SampleRate rate);
        long (*asioMessage) (long selector, long value, void* message, double* opt);
        Time* (*bufferSwitchTimeInfo) (Time* params, long doubleBufferIndex, Bool directProcess);
    };

    struct IASIO : public IUnknown
    {
        virtual Bool  init (void* sysHandle) = 0;
        virtual void  getDriverName (char* name) = 0;
        virtual long  getDriverVersion() = 0;
        virtual void  getErrorMessage (char* text) = 0;
        virtual Error start() = 0;
        virtual Error stop() = 0;
        virtual Error getChannels (long* numInputs, long* numOutputs) = 0;
        virtual Error getLatencies (long* inputLatency, long* outputLatency) = 0;
        virtual Error getBufferSize (long* minSize, long* maxSize, long* preferredSize, long* granularity) = 0;
        virtual Error canSampleRate (SampleRate rate) = 0;
        virtual Error getSampleRate (SampleRate* rate) = 0;
        virtual Error setSampleRate (SampleRate rate) = 0;
        virtual Error getClockSources (ClockSource* clocks, long* numSources) = 0;
        virtual Error setClockSource (long reference) = 0;
        virtual Error getSamplePosition (Samples* position, TimeStamp* stamp) = 0;
        virtual Error getChannelInfo (ChannelInfo* info) = 0;
        virtual Error createBuffers (BufferInfo* infos, long numChannels, long bufferSize, Callbacks* callbacks) = 0;
        virtual Error disposeBuffers() = 0;
        virtual Error controlPanel() = 0;
        virtual Error future (long selector, void* opt) = 0;
        virtual Error outputReady() = 0;
    };

    /** Lecture d'un échantillon ASIO (petit-boutiste : Windows) en float. */
    inline float read (long type, const void* buffer, int i)
    {
        const auto* p = static_cast<const uint8_t*> (buffer);
        switch (type)
        {
            case Int16LSB:   { int16_t v; std::memcpy (&v, p + i * 2, 2); return v / 32768.0f; }
            case Int24LSB:   { const uint8_t* q = p + i * 3; const int32_t v = (int32_t) ((uint32_t) q[0] << 8 | (uint32_t) q[1] << 16 | (uint32_t) q[2] << 24); return (float) (v / 2147483648.0); }
            case Int32LSB:   { int32_t v; std::memcpy (&v, p + i * 4, 4); return (float) (v / 2147483648.0); }
            case Float32LSB: { float v; std::memcpy (&v, p + i * 4, 4); return v; }
            case Float64LSB: { double v; std::memcpy (&v, p + i * 8, 8); return (float) v; }
            case Int32LSB16: { int32_t v; std::memcpy (&v, p + i * 4, 4); return (float) (v / 32768.0); }
            case Int32LSB18: { int32_t v; std::memcpy (&v, p + i * 4, 4); return (float) (v / 131072.0); }
            case Int32LSB20: { int32_t v; std::memcpy (&v, p + i * 4, 4); return (float) (v / 524288.0); }
            case Int32LSB24: { int32_t v; std::memcpy (&v, p + i * 4, 4); return (float) (v / 8388608.0); }
        }
        return 0.0f;
    }

    inline void write (long type, void* buffer, int i, float x)
    {
        auto* p = static_cast<uint8_t*> (buffer);
        const double d = std::max (-1.0, std::min (1.0, (double) x));
        switch (type)
        {
            case Int16LSB:   { const auto v = (int16_t) std::lround (d * 32767.0); std::memcpy (p + i * 2, &v, 2); break; }
            case Int24LSB:   { const auto v = (int32_t) std::lround (d * 8388607.0); uint8_t* q = p + i * 3; q[0] = (uint8_t) v; q[1] = (uint8_t) (v >> 8); q[2] = (uint8_t) (v >> 16); break; }
            case Int32LSB:   { const auto v = (int32_t) std::llround (d * 2147483647.0); std::memcpy (p + i * 4, &v, 4); break; }
            case Float32LSB: { const float v = (float) d; std::memcpy (p + i * 4, &v, 4); break; }
            case Float64LSB: { std::memcpy (p + i * 8, &d, 8); break; }
            case Int32LSB16: { const auto v = (int32_t) std::lround (d * 32767.0); std::memcpy (p + i * 4, &v, 4); break; }
            case Int32LSB18: { const auto v = (int32_t) std::lround (d * 131071.0); std::memcpy (p + i * 4, &v, 4); break; }
            case Int32LSB20: { const auto v = (int32_t) std::lround (d * 524287.0); std::memcpy (p + i * 4, &v, 4); break; }
            case Int32LSB24: { const auto v = (int32_t) std::lround (d * 8388607.0); std::memcpy (p + i * 4, &v, 4); break; }
        }
    }

    inline bool supported (long type)
    {
        switch (type)
        {
            case Int16LSB: case Int24LSB: case Int32LSB: case Float32LSB: case Float64LSB:
            case Int32LSB16: case Int32LSB18: case Int32LSB20: case Int32LSB24: return true;
        }
        return false;
    }

    inline const char* typeName (long type)
    {
        switch (type)
        {
            case Int16LSB: return "16 bits";
            case Int24LSB: return "24 bits";
            case Int32LSB: return "32 bits";
            case Float32LSB: return "32 bits flottant";
            case Float64LSB: return "64 bits flottant";
            case Int32LSB16: case Int32LSB18: case Int32LSB20: case Int32LSB24: return "24 bits dans 32";
        }
        return "format inconnu";
    }
}

namespace
{
    std::string narrow (const std::wstring& w)
    {
        if (w.empty()) return {};
        const int n = WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), nullptr, 0, nullptr, nullptr);
        std::string s ((size_t) n, '\0');
        WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), s.data(), n, nullptr, nullptr);
        return s;
    }

    /** Texte d'un pilote (en général en code page Windows) vers UTF-8. */
    std::string fromAnsi (const char* text)
    {
        const int n = MultiByteToWideChar (CP_ACP, 0, text, -1, nullptr, 0);
        if (n <= 1) return {};
        std::wstring w ((size_t) n - 1, L'\0');
        MultiByteToWideChar (CP_ACP, 0, text, -1, w.data(), n);
        return narrow (w);
    }

    struct DriverEntry { std::string name; CLSID clsid {}; };

    /** Pilotes ASIO installés : HKEY_LOCAL_MACHINE\SOFTWARE\ASIO\<nom>, valeur CLSID. */
    std::vector<DriverEntry> installedDrivers()
    {
        std::vector<DriverEntry> list;
        HKEY root = nullptr;
        if (RegOpenKeyExW (HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ, &root) != ERROR_SUCCESS) return list;
        for (DWORD i = 0;; ++i)
        {
            wchar_t name[256];
            DWORD nameLength = 256;
            if (RegEnumKeyExW (root, i, name, &nameLength, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            HKEY key = nullptr;
            if (RegOpenKeyExW (root, name, 0, KEY_READ, &key) != ERROR_SUCCESS) continue;
            wchar_t clsidText[128] = {};
            DWORD size = sizeof (clsidText), type = 0;
            if (RegQueryValueExW (key, L"CLSID", nullptr, &type, (LPBYTE) clsidText, &size) == ERROR_SUCCESS && type == REG_SZ)
            {
                DriverEntry e;
                e.name = narrow (name);
                if (SUCCEEDED (CLSIDFromString (clsidText, &e.clsid))) list.push_back (e);
            }
            RegCloseKey (key);
        }
        RegCloseKey (root);
        std::sort (list.begin(), list.end(), [] (const DriverEntry& a, const DriverEntry& b) { return a.name < b.name; });
        return list;
    }

    //==========================================================================
    /** Fil STA où vivent le pilote et ses appels (création, réglages, départ, arrêt, panneau). */
    class DriverThread
    {
    public:
        DriverThread()
        {
            std::promise<void> ready;
            auto started = ready.get_future();
            thread = std::thread ([this, &ready] { run (ready); });
            started.wait();
        }

        ~DriverThread()
        {
            call ([this] { quit = true; });
            if (thread.joinable()) thread.join();
        }

        /** Exécute f dans le fil du pilote et attend qu'il ait fini. */
        void call (std::function<void()> f)
        {
            if (GetCurrentThreadId() == threadId) { f(); return; }
            std::promise<void> done;
            auto finished = done.get_future();
            {
                const std::lock_guard<std::mutex> lock (mutex);
                tasks.push_back ([&f, &done] { f(); done.set_value(); });
            }
            PostThreadMessageW (threadId, WM_APP, 0, 0);
            finished.wait();
        }

        /** Exécute f dans le fil du pilote sans attendre (panneau de réglages du pilote). */
        void post (std::function<void()> f)
        {
            {
                const std::lock_guard<std::mutex> lock (mutex);
                tasks.push_back (std::move (f));
            }
            PostThreadMessageW (threadId, WM_APP, 0, 0);
        }

        HWND window() const { return hwnd; }

    private:
        void run (std::promise<void>& ready)
        {
            CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
            MSG msg;
            PeekMessageW (&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);   // crée la file de messages du fil
            threadId = GetCurrentThreadId();
            hwnd = CreateWindowExW (0, L"STATIC", L"JSG Guitar ASIO", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW (nullptr), nullptr);
            ready.set_value();

            while (! quit && GetMessageW (&msg, nullptr, 0, 0) > 0)
            {
                if (msg.hwnd == nullptr && msg.message == WM_APP) { runTasks(); continue; }
                TranslateMessage (&msg);
                DispatchMessageW (&msg);
            }
            runTasks();
            if (hwnd != nullptr) DestroyWindow (hwnd);
            CoUninitialize();
        }

        void runTasks()
        {
            for (;;)
            {
                std::function<void()> f;
                {
                    const std::lock_guard<std::mutex> lock (mutex);
                    if (tasks.empty()) return;
                    f = std::move (tasks.front());
                    tasks.pop_front();
                }
                f();
            }
        }

        std::thread thread;
        DWORD threadId = 0;
        HWND hwnd = nullptr;
        bool quit = false;
        std::mutex mutex;
        std::deque<std::function<void()>> tasks;
    };
}

//==============================================================================
class AsioBackend final : public AudioBackend
{
public:
    AsioBackend() = default;
    ~AsioBackend() override { stop(); }

    std::vector<AudioDevice> inputs() override { return {}; }
    std::vector<AudioDevice> outputs() override { return {}; }

    std::vector<AudioDevice> asioDrivers() override
    {
        std::vector<AudioDevice> list;
        for (const auto& d : installedDrivers()) list.push_back ({ d.name, d.name, false });
        return list;
    }

    bool isRunning() const override { return running.load(); }
    bool restartRequested() override { return resetRequested.exchange (false); }
    int glitchCount() const override { return overloads.load(); }

    std::string diagnostics() const override
    {
        if (! running.load()) return {};
        return "ASIO : " + std::to_string (callbacks.load()) + " passages, " + std::to_string (overloads.load()) + " surcharges signalées par le pilote";
    }

    bool start (const AudioConfig& config, Prepare prepare, Callback callback, AudioInfo& info, std::string& error) override
    {
        stop();
        const auto drivers = installedDrivers();
        if (drivers.empty()) { error = "aucun pilote ASIO installé"; return false; }

        const DriverEntry* entry = &drivers.front();
        for (const auto& d : drivers) if (d.name == config.asioDriver) entry = &d;

        bool ok = false;
        worker().call ([&] { ok = open (*entry, config, prepare, callback, info, error); });
        return ok;
    }

    void stop() override
    {
        if (driver == nullptr) return;
        worker().call ([this] { close(); });
    }

    bool showDriverPanel (std::string& error) override
    {
        if (driver == nullptr) { error = "le pilote ASIO n'est pas ouvert"; return false; }
        worker().post ([this] { if (driver != nullptr) driver->controlPanel(); });
        return true;
    }

private:
    DriverThread& worker()
    {
        if (thread == nullptr) thread = std::make_unique<DriverThread>();
        return *thread;
    }

    //==========================================================================
    bool open (const DriverEntry& entry, const AudioConfig& config, const Prepare& prepare, const Callback& callback,
               AudioInfo& info, std::string& error)
    {
        asio::IASIO* d = nullptr;
        HRESULT hr = CoCreateInstance (entry.clsid, nullptr, CLSCTX_INPROC_SERVER, entry.clsid, (void**) &d);
        if (FAILED (hr) || d == nullptr)
        {
            char text[32];
            std::snprintf (text, sizeof (text), "0x%08lX", (unsigned long) hr);
            error = entry.name + " : pilote impossible à charger (" + text + ")";
            return false;
        }
        driver = d;

        if (! d->init (worker().window()))
        {
            char message[256] = {};
            d->getErrorMessage (message);
            error = entry.name + " : " + (message[0] ? fromAnsi (message) : std::string ("le pilote refuse de démarrer (carte débranchée ?)"));
            releaseDriver();
            return false;
        }

        char name[64] = {};
        d->getDriverName (name);
        driverName = name[0] ? fromAnsi (name) : entry.name;

        long numIn = 0, numOut = 0;
        if (d->getChannels (&numIn, &numOut) != asio::OK || numOut < 1)
        {
            error = driverName + " : aucune sortie";
            releaseDriver();
            return false;
        }

        // Fréquence : celle demandée si le pilote l'accepte, sinon la sienne
        if (config.sampleRate > 0 && d->canSampleRate ((double) config.sampleRate) == asio::OK)
        {
            asio::SampleRate current = 0;
            d->getSampleRate (&current);
            if ((int) current != config.sampleRate) d->setSampleRate ((double) config.sampleRate);
        }
        asio::SampleRate rate = 0;
        if (d->getSampleRate (&rate) != asio::OK || rate < 8000.0 || rate > 384000.0) rate = 48000.0;
        sampleRate = (int) std::lround (rate);

        // Taille des tampons : la plus proche de celle demandée que le pilote accepte
        long minSize = 0, maxSize = 0, preferred = 0, granularity = 0;
        d->getBufferSize (&minSize, &maxSize, &preferred, &granularity);
        long size = chooseBufferSize (config.bufferFrames, minSize, maxSize, preferred, granularity);

        // Canaux : entrées 1 et 2, sorties 1 et 2
        nIn = (int) std::min<long> (2, std::max<long> (0, numIn));
        nOut = (int) std::min<long> (2, numOut);
        infos.assign ((size_t) (nIn + nOut), {});
        for (int c = 0; c < nIn; ++c)  { infos[(size_t) c].isInput = 1; infos[(size_t) c].channelNum = c; }
        for (int c = 0; c < nOut; ++c) { infos[(size_t) (nIn + c)].isInput = 0; infos[(size_t) (nIn + c)].channelNum = c; }

        static asio::Callbacks table { &onBufferSwitch, &onRateChange, &onMessage, &onBufferSwitchTimeInfo };
        active.store (this);
        asio::Error e = d->createBuffers (infos.data(), (long) infos.size(), size, &table);
        if (e != asio::OK && size != preferred && preferred > 0)
        {
            size = preferred;
            e = d->createBuffers (infos.data(), (long) infos.size(), size, &table);
        }
        if (e != asio::OK)
        {
            active.store (nullptr);
            error = driverName + " : tampons refusés (erreur " + std::to_string (e) + ")";
            releaseDriver();
            return false;
        }
        buffersCreated = true;
        block = (int) size;

        // Formats des canaux
        types.assign (infos.size(), asio::Float32LSB);
        std::string formatName;
        for (size_t i = 0; i < infos.size(); ++i)
        {
            asio::ChannelInfo ci {};
            ci.channel = infos[i].channelNum;
            ci.isInput = infos[i].isInput;
            if (d->getChannelInfo (&ci) == asio::OK) types[i] = ci.type;
            if (! asio::supported (types[i]))
            {
                error = driverName + " : format d'échantillons non géré (" + std::to_string (types[i]) + ")";
                close();
                return false;
            }
        }
        formatName = asio::typeName (types[(size_t) nIn]);

        long inLatency = 0, outLatency = 0;
        d->getLatencies (&inLatency, &outLatency);
        postOutput = d->outputReady() == asio::OK;

        inBlock.assign ((size_t) block * 2, 0.0f);
        outBlock.assign ((size_t) block * 2, 0.0f);
        process = callback;
        callbacks.store (0);
        overloads.store (0);
        resetRequested.store (false);

        prepare (sampleRate, block);

        if (d->start() != asio::OK)
        {
            error = driverName + " : démarrage refusé";
            close();
            return false;
        }
        running.store (true);

        info = {};
        info.running = true;
        info.exclusive = true;
        info.asio = true;
        info.sampleRate = sampleRate;
        info.blockSize = block;
        info.inputChannels = nIn;
        info.outputChannels = 2;
        info.inputLatencyMs = 1000.0 * (inLatency > 0 ? inLatency : block) / sampleRate;
        info.outputLatencyMs = 1000.0 * (outLatency > 0 ? outLatency : block) / sampleRate;
        info.inputName = nIn > 0 ? driverName : "(aucune entrée)";
        info.outputName = driverName;
        info.format = "ASIO, " + formatName + ", tampon " + std::to_string (block) + " (le pilote accepte "
                    + std::to_string (minSize) + " à " + std::to_string (maxSize) + ")";
        return true;
    }

    static long chooseBufferSize (int wanted, long minSize, long maxSize, long preferred, long granularity)
    {
        if (minSize <= 0 || maxSize < minSize) return preferred > 0 ? preferred : 256;
        const long want = std::max (minSize, std::min (maxSize, (long) wanted));
        if (granularity == -1)
        {
            // Puissances de deux seulement
            long size = 1;
            while (size < want) size *= 2;
            return std::max (minSize, std::min (maxSize, size));
        }
        if (granularity <= 0 || minSize == maxSize) return preferred > 0 ? preferred : minSize;
        const long steps = (want - minSize + granularity - 1) / granularity;
        return std::min (maxSize, minSize + steps * granularity);
    }

    void close()
    {
        if (driver == nullptr) return;
        if (running.exchange (false)) driver->stop();
        if (buffersCreated) { driver->disposeBuffers(); buffersCreated = false; }
        active.store (nullptr);
        releaseDriver();
    }

    void releaseDriver()
    {
        if (driver != nullptr) { driver->Release(); driver = nullptr; }
    }

    //==========================================================================
    // Appelés par le pilote, dans son fil audio
    void bufferSwitch (long index)
    {
        if (! running.load (std::memory_order_relaxed) || index < 0 || index > 1) return;
        callbacks.fetch_add (1, std::memory_order_relaxed);

        float* in[2] = { inBlock.data(), inBlock.data() + block };
        for (int c = 0; c < nIn; ++c)
        {
            const void* buffer = infos[(size_t) c].buffers[index];
            const long type = types[(size_t) c];
            for (int i = 0; i < block; ++i) in[c][i] = asio::read (type, buffer, i);
        }
        if (nIn == 1) std::copy_n (in[0], block, in[1]);

        float* out[2] = { outBlock.data(), outBlock.data() + block };
        const float* const ins[2] = { in[0], in[1] };
        process (ins, nIn, out, 2, block);

        for (int c = 0; c < nOut; ++c)
        {
            void* buffer = infos[(size_t) (nIn + c)].buffers[index];
            const long type = types[(size_t) (nIn + c)];
            const float* src = nOut == 1 ? out[0] : out[c];
            for (int i = 0; i < block; ++i) asio::write (type, buffer, i, src[i]);
        }

        if (postOutput) driver->outputReady();
    }

    static void onBufferSwitch (long index, asio::Bool) { if (auto* b = active.load()) b->bufferSwitch (index); }

    static asio::Time* onBufferSwitchTimeInfo (asio::Time* params, long index, asio::Bool)
    {
        if (auto* b = active.load()) b->bufferSwitch (index);
        return params;
    }

    static void onRateChange (asio::SampleRate) { if (auto* b = active.load()) b->resetRequested.store (true); }

    static long onMessage (long selector, long value, void*, double*)
    {
        auto* b = active.load();
        switch (selector)
        {
            case asio::SelectorSupported:
                return (value == asio::EngineVersion || value == asio::ResetRequest || value == asio::ResyncRequest
                        || value == asio::LatenciesChanged || value == asio::BufferSizeChange || value == asio::Overload) ? 1 : 0;
            case asio::EngineVersion:    return 2;
            case asio::ResetRequest:
            case asio::BufferSizeChange: if (b != nullptr) b->resetRequested.store (true); return 1;
            case asio::ResyncRequest:    return 1;
            case asio::LatenciesChanged: return 1;
            case asio::Overload:         if (b != nullptr) b->overloads.fetch_add (1); return 1;
            case asio::SupportsTimeInfo: return 0;
            default:                     return 0;
        }
    }

    static inline std::atomic<AsioBackend*> active { nullptr };

    std::unique_ptr<DriverThread> thread;
    asio::IASIO* driver = nullptr;
    std::string driverName;
    std::vector<asio::BufferInfo> infos;
    std::vector<long> types;
    std::vector<float> inBlock, outBlock;
    Callback process;
    int nIn = 0, nOut = 0, block = 256, sampleRate = 48000;
    bool buffersCreated = false, postOutput = false;
    std::atomic<bool> running { false }, resetRequested { false };
    std::atomic<int> callbacks { 0 }, overloads { 0 };
};

//==============================================================================
/** Carte son de la version Windows : WASAPI ou ASIO selon la configuration. */
class WindowsBackend final : public AudioBackend
{
public:
    WindowsBackend() : wasapi (createWasapiBackend()) {}
    ~WindowsBackend() override { stop(); }

    std::vector<AudioDevice> inputs() override { return wasapi->inputs(); }
    std::vector<AudioDevice> outputs() override { return wasapi->outputs(); }
    std::vector<AudioDevice> asioDrivers() override { return asio.asioDrivers(); }

    bool start (const AudioConfig& config, Prepare prepare, Callback callback, AudioInfo& info, std::string& error) override
    {
        stop();
        current = config.asio ? static_cast<AudioBackend*> (&asio) : wasapi.get();
        return current->start (config, prepare, callback, info, error);
    }

    void stop() override
    {
        wasapi->stop();
        asio.stop();
    }

    bool isRunning() const override { return current != nullptr && current->isRunning(); }
    double inputQueueMs() const override { return current != nullptr ? current->inputQueueMs() : 0.0; }
    int glitchCount() const override { return current != nullptr ? current->glitchCount() : 0; }
    int inputPacketFrames() const override { return current != nullptr ? current->inputPacketFrames() : 0; }
    std::string diagnostics() const override { return current != nullptr ? current->diagnostics() : std::string(); }
    bool restartRequested() override { return current == &asio && asio.restartRequested(); }

    bool showDriverPanel (std::string& error) override
    {
        if (current != &asio) { error = "le panneau du pilote n'existe qu'en mode ASIO"; return false; }
        return asio.showDriverPanel (error);
    }

private:
    std::unique_ptr<AudioBackend> wasapi;
    AsioBackend asio;
    AudioBackend* current = nullptr;
};

std::unique_ptr<AudioBackend> createAudioBackend() { return std::make_unique<WindowsBackend>(); }

} // namespace jsg
