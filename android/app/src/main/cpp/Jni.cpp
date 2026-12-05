#include <jni.h>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "AndroidPictures.h"
#include "DemoAir.h"
#include "ragtime/client/Station.h"
#include "ragtime/speech/Lexicon.h"
#include "ragtime/voice/Chain.h"
#include "ragtime/voice/Sotto.h"
#include "ragtime/voice/Voice.h"

namespace
{
std::mutex mutex;
std::map<jlong, std::unique_ptr<ragtime::client::Station>> clients;
jlong nextId = 1;

std::vector<uint8_t> bytes(JNIEnv* env, jbyteArray array)
{
    if (!array) throw std::invalid_argument("Missing byte array");
    auto size = env->GetArrayLength(array);
    std::vector<uint8_t> result((size_t)size);
    env->GetByteArrayRegion(array, 0, size, reinterpret_cast<jbyte*>(result.data()));
    return result;
}
std::string string(JNIEnv* env, jbyteArray array)
{
    auto value = bytes(env, array);
    return {value.begin(), value.end()};
}
jbyteArray array(JNIEnv* env, const std::vector<uint8_t>& value)
{
    auto result = env->NewByteArray((jsize)value.size());
    if (result && !value.empty()) env->SetByteArrayRegion(result, 0, (jsize)value.size(), reinterpret_cast<const jbyte*>(value.data()));
    return result;
}
void fail(JNIEnv* env, const std::exception& error)
{
    if (env->ExceptionCheck()) return;
    // Exception messages are ASCII here; protocol text uses byte arrays.
    auto type = env->FindClass("java/lang/IllegalStateException");
    if (type) env->ThrowNew(type, error.what());
}
} // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_org_ragtime_radio_NativeCore_create(JNIEnv* env, jobject, jbyteArray call, jbyteArray locator, jbyteArray path, jbyteArray version, jlong now)
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex);
        // The Hello names Raggety and its build; pictures come without asking
        // only where this library has the codecs to show them.
        const ragtime::client::Station::Options options{"Raggety " + string(env, version),
                                                        ragtime::android::picturesAvailable()};
        auto client = std::make_unique<ragtime::client::Station>(string(env, call), string(env, locator), string(env, path),
                                                                 (uint64_t)now, options);
        auto id = nextId++;
        clients.emplace(id, std::move(client));
        return id;
    }
    catch (const std::exception& e) { fail(env, e); }
    catch (...) { env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), "Native creation failed"); }
    return 0;
}
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_invoke(JNIEnv* env, jobject, jlong id, jint operation, jbyteArray input, jlong now)
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto found = clients.find(id);
        if (found == clients.end()) throw std::runtime_error("Native client is closed");
        auto& client = *found->second;
        std::vector<uint8_t> result;
        if (operation == 0) client.connected((uint64_t)now);
        else if (operation == 1) client.disconnected((uint64_t)now);
        else if (operation == 2) client.dataPort(true, (uint64_t)now);
        else if (operation == 3) client.dataPort(false, (uint64_t)now);
        else if (operation == 4) client.tick((uint64_t)now);
        else if (operation >= 10 && operation <= 12) client.receive(operation - 10, bytes(env, input), (uint64_t)now);
        else if (operation >= 20 && operation <= 22) result = client.output(operation - 20, (uint64_t)now);
        else if (operation == 30) { auto text = client.snapshot((uint64_t)now); result.assign(text.begin(), text.end()); }
        else if (operation == 31) result = client.pictureBytes(string(env, input), (uint64_t)now);
        else if (operation == 40)
        {
            auto text = string(env, input);
            auto split = text.find('\0');
            if (split == std::string::npos) throw std::invalid_argument("Missing action separator");
            result.push_back(client.action(text.substr(0, split), text.substr(split + 1), (uint64_t)now) ? 1 : 0);
        }
        else throw std::invalid_argument("Unknown native operation");
        return array(env, result);
    }
    catch (const std::exception& e) { fail(env, e); }
    catch (...) { env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), "Native operation failed"); }
    return nullptr;
}
// Inline pictures. None of these touch a client or its lock: a picture is
// decoded on a thread of the app's own while the link carries on.
extern "C" JNIEXPORT jboolean JNICALL
Java_org_ragtime_radio_NativeCore_picturesAvailable(JNIEnv*, jobject)
{
    return ragtime::android::picturesAvailable() ? JNI_TRUE : JNI_FALSE;
}
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_encodePicture(JNIEnv* env, jobject, jbyteArray rgba, jint width, jint height, jint maxSide, jint maxBytes)
{
    try
    {
        const auto pixels = bytes(env, rgba);
        if (width <= 0 || height <= 0 || pixels.size() != (size_t)width * (size_t)height * 4)
            throw std::invalid_argument("The picture's pixels do not match its size");
        std::string error;
        const auto coded = ragtime::android::encodePicture(pixels.data(), width, height, maxSide, (uint64_t)std::max(0, (int)maxBytes), error);
        if (coded.empty()) throw std::runtime_error(error.empty() ? "The picture could not be coded" : error);
        return array(env, coded);
    }
    catch (const std::exception& e) { fail(env, e); }
    catch (...) { env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), "The picture could not be coded"); }
    return nullptr;
}
// Empty when there is no picture to show yet: that is no error.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_decodePicture(JNIEnv* env, jobject, jbyteArray coded, jint maxSide)
{
    try
    {
        const auto in = bytes(env, coded);
        std::string error;
        return array(env, ragtime::android::decodePicture(in.data(), in.size(), maxSide, error));
    }
    catch (const std::exception& e) { fail(env, e); }
    catch (...) { env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), "The picture could not be read"); }
    return nullptr;
}
// The sheet's crops: x, y, width and height in the pixels given.
extern "C" JNIEXPORT jintArray JNICALL
Java_org_ragtime_radio_NativeCore_cropPicture(JNIEnv* env, jobject, jbyteArray rgba, jint width, jint height, jint mode)
{
    try
    {
        const auto pixels = bytes(env, rgba);
        if (width <= 0 || height <= 0 || pixels.size() != (size_t)width * (size_t)height * 4)
            throw std::invalid_argument("The picture's pixels do not match its size");
        const auto r = ragtime::android::cropPicture(pixels.data(), width, height, mode);
        const jint out[4] = {r[0], r[1], r[2], r[3]};
        auto result = env->NewIntArray(4);
        if (result) env->SetIntArrayRegion(result, 0, 4, out);
        return result;
    }
    catch (const std::exception& e) { fail(env, e); }
    return nullptr;
}
// Cool-chic fits, each on a thread of its own (AndroidPictures.h's
// CoolChicFit), by a number the app holds until it closes the fit.
namespace
{
std::mutex fitMutex;
std::map<jlong, std::shared_ptr<ragtime::android::CoolChicFit>> fits;
jlong nextFit = 1;
std::shared_ptr<ragtime::android::CoolChicFit> fitOf(jlong id)
{
    std::lock_guard<std::mutex> hold(fitMutex);
    auto found = fits.find(id);
    if (found == fits.end()) throw std::invalid_argument("No such fit");
    return found->second;
}
} // namespace
extern "C" JNIEXPORT jlong JNICALL
Java_org_ragtime_radio_NativeCore_fitStart(JNIEnv* env, jobject, jbyteArray rgba, jint width, jint height, jint maxSide, jint maxBytes)
{
    try
    {
        const auto pixels = bytes(env, rgba);
        if (width <= 0 || height <= 0 || pixels.size() != (size_t)width * (size_t)height * 4)
            throw std::invalid_argument("The picture's pixels do not match its size");
        auto fit = std::make_shared<ragtime::android::CoolChicFit>(pixels.data(), width, height, maxSide,
                                                                    (uint64_t)std::max(0, (int)maxBytes));
        std::lock_guard<std::mutex> hold(fitMutex);
        const jlong id = nextFit++;
        fits[id] = std::move(fit);
        return id;
    }
    catch (const std::exception& e) { fail(env, e); }
    return 0;
}
extern "C" JNIEXPORT jdouble JNICALL
Java_org_ragtime_radio_NativeCore_fitDone(JNIEnv* env, jobject, jlong id)
{
    try { return fitOf(id)->done(); }
    catch (const std::exception& e) { fail(env, e); }
    return 0.0;
}
extern "C" JNIEXPORT jboolean JNICALL
Java_org_ragtime_radio_NativeCore_fitFinished(JNIEnv* env, jobject, jlong id)
{
    try { return fitOf(id)->finished() ? JNI_TRUE : JNI_FALSE; }
    catch (const std::exception& e) { fail(env, e); }
    return JNI_TRUE;
}
// The picture as the fit has it, as decodePicture gives one; empty when
// nothing has changed since last asked.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_fitPreview(JNIEnv* env, jobject, jlong id)
{
    try { return array(env, fitOf(id)->preview()); }
    catch (const std::exception& e) { fail(env, e); }
    return nullptr;
}
// The stream once finished (empty before); a fit that failed throws its reason.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_fitResult(JNIEnv* env, jobject, jlong id)
{
    try
    {
        auto fit = fitOf(id);
        if (!fit->finished()) return array(env, {});
        std::string error;
        const auto stream = fit->result(error);
        if (stream.empty()) throw std::runtime_error(error.empty() ? "Cool-chic could not fit the picture" : error);
        return array(env, stream);
    }
    catch (const std::exception& e) { fail(env, e); }
    return nullptr;
}
extern "C" JNIEXPORT void JNICALL
Java_org_ragtime_radio_NativeCore_fitCancel(JNIEnv* env, jobject, jlong id)
{
    try { fitOf(id)->cancel(); }
    catch (const std::exception& e) { fail(env, e); }
}
// Drops the fit, cancelling it and waiting for its thread (a step or two),
// outside the lock.
extern "C" JNIEXPORT void JNICALL
Java_org_ragtime_radio_NativeCore_fitClose(JNIEnv*, jobject, jlong id)
{
    std::shared_ptr<ragtime::android::CoolChicFit> fit;
    {
        std::lock_guard<std::mutex> hold(fitMutex);
        auto found = fits.find(id);
        if (found == fits.end()) return;
        fit = std::move(found->second);
        fits.erase(found);
    }
    fit->cancel();
    fit.reset();
}
// Speech (core's speech::Lexicon): a line as words the voice says well, and
// what the recogniser heard as ham text. Pure functions: no client, no lock.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_speakable(JNIEnv* env, jobject, jbyteArray text, jboolean phonetics)
{
    try
    {
        ragtime::speech::SpeakOptions options;
        options.phonetics = phonetics == JNI_TRUE;
        const auto said = ragtime::speech::speakable(string(env, text), options);
        return array(env, std::vector<uint8_t>(said.begin(), said.end()));
    }
    catch (const std::exception& e) { fail(env, e); }
    return nullptr;
}
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_dictated(JNIEnv* env, jobject, jbyteArray heard)
{
    try
    {
        const auto text = ragtime::speech::fromDictation(string(env, heard));
        return array(env, std::vector<uint8_t>(text.begin(), text.end()));
    }
    catch (const std::exception& e) { fail(env, e); }
    return nullptr;
}
// Voice messages: libsotto, built beside this library into the APK and
// loaded at run time (ragtime/voice/Sotto.h), never linked. No client and
// no lock: each call makes its own encoder or decoder.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_voiceProblem(JNIEnv* env, jobject)
{
    const auto& sotto = ragtime::voice::Sotto::library();
    const std::string why = sotto.available() ? "" : sotto.info().why;
    return array(env, std::vector<uint8_t>(why.begin(), why.end()));
}
extern "C" JNIEXPORT jintArray JNICALL
Java_org_ragtime_radio_NativeCore_voiceSends(JNIEnv* env, jobject)
{
    const auto& sotto = ragtime::voice::Sotto::library();
    std::vector<jint> codecs;
    if (sotto.available())
        for (uint8_t codec : sotto.info().sends) codecs.push_back(codec);
    auto result = env->NewIntArray((jsize)codecs.size());
    if (result && !codecs.empty()) env->SetIntArrayRegion(result, 0, (jsize)codecs.size(), codecs.data());
    return result;
}
// A .sot file, or as much of it as has come, to its sound: 16 kHz mono,
// sample 0 the clip's start. Empty when there is nothing to play.
extern "C" JNIEXPORT jshortArray JNICALL
Java_org_ragtime_radio_NativeCore_decodeVoice(JNIEnv* env, jobject, jbyteArray coded)
{
    try
    {
        const auto file = bytes(env, coded);
        ragtime::voice::Clip clip;
        std::vector<int16_t> sound;
        if (ragtime::voice::readSot(file, clip) == ragtime::voice::ReadResult::Ok && !clip.frames.empty())
            if (auto decoder = ragtime::voice::Sotto::library().decoder(clip.codec))
                sound = decoder->decodeClip(clip.frames, clip.good);
        auto result = env->NewShortArray((jsize)sound.size());
        if (result && !sound.empty())
            env->SetShortArrayRegion(result, 0, (jsize)sound.size(), reinterpret_cast<const jshort*>(sound.data()));
        return result;
    }
    catch (const std::exception& e) { fail(env, e); }
    return nullptr;
}
// The microphone's clip, at its own rate, through the voice chain (the
// high-pass, the leveller and the limiter, aimed at sotto's levels; the
// phone's own noise suppressor stands in for RNNoise) and sotto, as the
// .sot file to send: empty for nothing but silence, or a clip too long.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_ragtime_radio_NativeCore_encodeVoice(JNIEnv* env, jobject, jshortArray pcm, jint rate, jint codec)
{
    try
    {
        if (!pcm) throw std::invalid_argument("Missing sound");
        if (rate < 8000 || rate > 96000) throw std::invalid_argument("Unusable sample rate");
        const auto& sotto = ragtime::voice::Sotto::library();
        if (!sotto.available()) throw std::runtime_error(sotto.info().why);
        if (!sotto.sends((uint8_t)codec)) throw std::invalid_argument("This libsotto cannot send that rate");
        const jsize count = env->GetArrayLength(pcm);
        std::vector<int16_t> in((size_t)count);
        env->GetShortArrayRegion(pcm, 0, count, reinterpret_cast<jshort*>(in.data()));
        ragtime::voice::Chain chain(rate);
        auto settings = chain.settings();
        settings.noiseIn = false;
        chain.setSettings(settings);
        chain.startClip();
        auto encoder = sotto.encoder((uint8_t)codec);
        if (!encoder) throw std::runtime_error("libsotto gave no encoder");
        std::vector<ragtime::voice::SottoFrame> frames;
        std::vector<float> block, out;
        std::vector<int16_t> samples;
        auto code = [&] {
            samples.resize(out.size());
            ragtime::voice::toPcm16(out.data(), out.size(), samples.data());
            encoder->push(samples.data(), samples.size(), frames);
            out.clear();
        };
        constexpr size_t STEP = 4800;
        for (size_t at = 0; at < in.size(); at += STEP)
        {
            const size_t n = std::min(STEP, in.size() - at);
            block.resize(n);
            for (size_t i = 0; i < n; i++) block[i] = in[at + i] / 32768.0f;
            chain.process(block.data(), n, out);
            code();
        }
        chain.finish(out);
        code();
        encoder->flush(frames);
        return array(env, ragtime::voice::makeSot(frames, ragtime::voice::PauseGate(), (uint8_t)codec));
    }
    catch (const std::exception& e) { fail(env, e); }
    return nullptr;
}
// Demo mode's net: one at a time, on a thread of its own. Returns its
// operator host's KISS and command ports on loopback.
namespace
{
std::mutex demoMutex;
std::unique_ptr<ragtime::android::DemoRunner> demo;
} // namespace
extern "C" JNIEXPORT jintArray JNICALL
Java_org_ragtime_radio_NativeCore_demoStart(JNIEnv* env, jobject, jbyteArray folder, jbyteArray call)
{
    try
    {
        std::lock_guard<std::mutex> lock(demoMutex);
        demo.reset();
        demo = std::make_unique<ragtime::android::DemoRunner>(string(env, folder), string(env, call));
        const jint ports[2] = {demo->kissPort(), demo->commandPort()};
        auto result = env->NewIntArray(2);
        if (result) env->SetIntArrayRegion(result, 0, 2, ports);
        return result;
    }
    catch (const std::exception& e) { fail(env, e); }
    catch (...) { env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), "The demo could not start"); }
    return nullptr;
}
extern "C" JNIEXPORT void JNICALL
Java_org_ragtime_radio_NativeCore_demoStop(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(demoMutex);
    demo.reset();
}
extern "C" JNIEXPORT void JNICALL
Java_org_ragtime_radio_NativeCore_destroy(JNIEnv*, jobject, jlong id)
{
    std::lock_guard<std::mutex> lock(mutex);
    clients.erase(id);
}
