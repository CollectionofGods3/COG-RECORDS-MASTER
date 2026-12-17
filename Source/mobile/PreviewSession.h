#pragma once
#include "PrivateImport.h"
#include "../engine/MasteringEngine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "../engine/AudioCore.h"
#include "../dsp/VocalTreatment.h"
#include <cmath>
#include <memory>

namespace apex::mobile
{
// Worker-thread building block; not a UI, Android storage adapter or final export.
// The owner must keep the session alive and join its worker before destruction.
// It stores an imported source and all previews only inside the app-private session.
class PreviewSession
{
public:
    juce::Result create (const juce::File& privateCacheRoot) { return files.create (privateCacheRoot); }

    juce::Result import (juce::InputStream& stream, const juce::String& name,
                         std::uint64_t maxImportBytes, const std::atomic<bool>* cancel = nullptr)
    {
        // Never silently retain the previous source when a new selection fails.
        clearInput();
        juce::File candidate;
        auto result = files.copyInput (stream, name, maxImportBytes, candidate, cancel);
        if (result.wasOk()) input = candidate;
        return result;
    }

    // Called on the session worker only; previews are independent of the input copy.
    void clearInput()
    {
        if (input != juce::File()) input.deleteFile();
        input = juce::File();
    }

    struct PreviewResult
    {
        juce::Result status = juce::Result::fail ("No preview created.");
        juce::File file;
        apex::engine::MasteringResult mastering;
    };

    // maxInputFrames is an optional early size guard in frames (one sample
    // per channel); zero means no length limit. No number is an OS memory
    // guarantee; very long songs or device pressure can still fail.
    // The output is a private preview, never an approved final export.
    PreviewResult render (const juce::String& preset, float target, std::uint64_t maxInputFrames,
                          const std::atomic<bool>* cancel = nullptr,
                          std::function<void (apex::engine::MasteringPhase)> onPhase = {},
                          const juce::StringArray& overrides = {},
                          const apex::treatment::TreatmentConfig* treatment = nullptr)
    {
        PreviewResult result;
        if (! input.existsAsFile() || preset.isEmpty() || ! std::isfinite (target)
            || target < -70 || target > 0)
        {
            result.status = juce::Result::fail ("Choose an input and valid settings.");
            return result;
        }
        const auto preview = files.newPreviewFile();
        if (preview == juce::File()) return result;
        juce::StringArray args { input.getFullPathName(), preview.getFullPathName(), "--preset", preset,
                                 "--target", juce::String (target, 2), "--bits", "24",
                                 "--no-overwrite", "--machine-report" };
        // Overrides are passed as separate arguments and validated by the engine.
        for (const auto& value : overrides) { args.add ("--set"); args.add (value); }
        result.mastering = apex::engine::runMastering (args, { maxInputFrames, cancel, std::move (onPhase) });
        const auto code = result.mastering.exitCode;
        // Codes 3 and 4 mean a verified render may exist with unmet distribution
        // targets. A code 4 can also mean no render; both file and report are required.
        if ((code == 0 || code == 3 || code == 4) && preview.existsAsFile()
            && result.mastering.report.isObject())
        {
            result.file = preview;
            result.status = juce::Result::ok();
            if (treatment != nullptr && treatment->enabled)
            {
                const auto outcome = applyTreatment (result.file, *treatment, cancel, result.mastering);
                if (outcome == TreatmentOutcome::cancelled)
                {
                    if (result.file.existsAsFile()) result.file.deleteFile();
                    result.file = juce::File();
                    result.status = juce::Result::fail ("Preview cancelled during vocal treatment.");
                }
                // replaced/skipped keep result.file; skip leaves the mastered
                // file untouched and records why in the report.
            }
        }
        else
        {
            preview.deleteFile();
            result.status = juce::Result::fail (result.mastering.error.isNotEmpty()
                                                ? result.mastering.error : "Could not create a verified preview.");
        }
        return result;
    }
private:
    enum class TreatmentOutcome { cancelled, replaced, skipped };

    // Post-master treatment on the private preview only. The mastered file is
    // never overwritten in place: a sibling temp is written, read back, and only
    // then swapped in. Cancellation or any failure leaves the mastered preview
    // untouched (cancel deletes it via the caller's normal cancel path).
    static TreatmentOutcome applyTreatment (juce::File& preview, const apex::treatment::TreatmentConfig& config,
                                            const std::atomic<bool>* cancel, apex::engine::MasteringResult& mastering)
    {
        auto note = [&] (const char* text) {
            if (auto* obj = mastering.report.getDynamicObject())
            {
                auto* state = new juce::DynamicObject();
                state->setProperty ("applied", false);
                state->setProperty ("message", juce::String (text));
                obj->setProperty ("vocalTreatment", juce::var (state));
            }
        };
        if (cancel != nullptr && cancel->load()) return TreatmentOutcome::cancelled;
        bool swapped = false; // set once the treated file has replaced the mastered one
        try
        {
            juce::WavAudioFormat format;
            std::unique_ptr<juce::InputStream> stream (preview.createInputStream());
            std::unique_ptr<juce::AudioFormatReader> reader (
                stream != nullptr ? format.createReaderFor (stream.release(), true) : nullptr);
            if (reader == nullptr || reader->numChannels < 1 || reader->numChannels > 2
                || reader->lengthInSamples <= 0 || reader->lengthInSamples > 0x7fffffff
                || ! std::isfinite (reader->sampleRate) || reader->sampleRate < 8000)
            {
                note ("preview could not be reopened for vocal treatment; the mastered file is unchanged");
                return TreatmentOutcome::skipped;
            }
            const int channels = static_cast<int> (reader->numChannels);
            const auto frames = static_cast<int> (reader->lengthInSamples);
            const double sampleRateUsed = reader->sampleRate;
            juce::AudioBuffer<float> buffer (channels, frames);
            if (! reader->read (&buffer, 0, frames, 0, true, true))
            {
                note ("preview could not be read for vocal treatment; the mastered file is unchanged");
                return TreatmentOutcome::skipped;
            }
            reader.reset(); stream.reset();
            float* pointers[2] = { buffer.getWritePointer (0), channels > 1 ? buffer.getWritePointer (1) : nullptr };
            const auto stats = apex::treatment::applyVocalTreatment (
                pointers, channels, static_cast<std::size_t> (frames), sampleRateUsed, config, cancel);
            if (stats.cancelled) return TreatmentOutcome::cancelled;
            auto attach = [&] (const apex::treatment::TreatmentStats& value) {
                if (auto* obj = mastering.report.getDynamicObject())
                {
                    auto* state = new juce::DynamicObject();
                    state->setProperty ("applied", value.applied);
                    state->setProperty ("message", juce::String (value.message));
                    state->setProperty ("segments", value.segments);
                    state->setProperty ("correctedSegments", value.correctedSegments);
                    state->setProperty ("failedSegments", value.failedSegments);
                    state->setProperty ("medianCents", value.medianCents);
                    state->setProperty ("scaledDown", value.scaledDown);
                    obj->setProperty ("vocalTreatment", juce::var (state));
                }
            };
            if (! stats.applied)
            {
                attach (stats);
                return TreatmentOutcome::skipped;
            }
            // Re-run the same distribution checks the engine used, but only
            // commit them to the report after the treated file is in place.
            // Measuring first means cancellation here leaves the file untouched.
            const auto measured = apex::engine::measure (buffer, sampleRateUsed, cancel);
            // juce::var supports defaulting getProperty; DynamicObject does not.
            const juce::var reportCopy = mastering.report;
            const double target = reportCopy.getProperty ("target", -16.0);
            const double ceiling = reportCopy.getProperty ("ceiling", -1.0);
            const bool loudnessChecked = reportCopy.getProperty ("loudnessChecked", true);
            const bool tpOk = measured.truePeak <= ceiling + 0.05f;
            const bool lufsOk = measured.integrated > -70.0f && std::abs (measured.integrated - target) <= 0.5f;
            auto commitReport = [&] {
                if (auto* reportObject = mastering.report.getDynamicObject())
                {
                    if (auto* output = mastering.report.getProperty ("output", {}).getDynamicObject())
                    {
                        output->setProperty ("loudnessAvailable", measured.integrated > -70.0f);
                        output->setProperty ("integrated", measured.integrated);
                        output->setProperty ("truePeak", measured.truePeak);
                        output->setProperty ("samplePeak", measured.samplePeak);
                    }
                    reportObject->setProperty ("peakOk", tpOk);
                    reportObject->setProperty ("loudnessOk", lufsOk);
                }
                mastering.exitCode = ! tpOk ? 3 : (! loudnessChecked || lufsOk ? 0 : 4);
                attach (stats);
            };
            // Write a sibling temp, verify it can be reopened with the same
            // geometry, then swap. Never delete the mastered preview first.
            const auto temp = preview.getNonexistentChildFile ("apex-treated", ".wav", false);
            bool written = false;
            {
                std::unique_ptr<juce::OutputStream> out (temp.createOutputStream());
                std::unique_ptr<juce::AudioFormatWriter> writer;
                if (out != nullptr)
                {
                    // createWriterFor takes ownership only on success.
                    writer.reset (format.createWriterFor (out.get(), sampleRateUsed,
                                                          static_cast<unsigned> (channels), 24, {}, 0));
                    if (writer != nullptr) out.release();
                }
                if (writer != nullptr)
                {
                    written = writer->writeFromAudioSampleBuffer (buffer, 0, frames);
                    writer->flush();
                }
                writer.reset();
            }
            if (! written)
            {
                temp.deleteFile();
                note ("treated preview could not be written; the mastered file is unchanged");
                return TreatmentOutcome::skipped;
            }
            std::unique_ptr<juce::InputStream> verifyStream (temp.createInputStream());
            std::unique_ptr<juce::AudioFormatReader> verifier (
                verifyStream != nullptr ? format.createReaderFor (verifyStream.release(), true) : nullptr);
            const bool geometryOk = verifier != nullptr && verifier->numChannels == static_cast<unsigned> (channels)
                && verifier->lengthInSamples == frames
                && std::abs (verifier->sampleRate - sampleRateUsed) < 0.5;
            bool samplesOk = geometryOk;
            if (samplesOk)
            {
                juce::AudioBuffer<float> check (channels, std::min (frames, 4096));
                const int count = check.getNumSamples();
                samplesOk = verifier->read (&check, 0, count, 0, true, true);
                if (samplesOk)
                    for (int c = 0; c < channels && samplesOk; ++c)
                        for (int i = 0; i < count; ++i)
                            if (! std::isfinite (check.getSample (c, i))
                                || std::abs (check.getSample (c, i) - buffer.getSample (c, i)) > 2.e-6f)
                            { samplesOk = false; break; }
            }
            verifier.reset(); verifyStream.reset();
            if (! samplesOk)
            {
                temp.deleteFile();
                note ("treated preview failed read-back verification; the mastered file is unchanged");
                return TreatmentOutcome::skipped;
            }
            // moveFileTo removes an existing destination first; if the move then
            // fails, the verified temp survives for the fallback below.
            if (temp.moveFileTo (preview))
            {
                swapped = true; commitReport(); return TreatmentOutcome::replaced;
            }
            // If the swap fails, keep the verified treated file under its temp
            // name so no verified audio is lost; the caller tracks result.file.
            if (temp.existsAsFile())
            {
                swapped = true; preview = temp; commitReport(); return TreatmentOutcome::replaced;
            }
            note ("treated preview could not replace the mastered file; the mastered file is unchanged");
            return TreatmentOutcome::skipped;
        }
        catch (const apex::engine::Cancelled&)
        {
            return TreatmentOutcome::cancelled;
        }
        catch (...)
        {
            // A failure after the swap leaves treated audio in place; say so
            // instead of claiming the mastered file survived.
            if (swapped) { note ("treated preview was written, but its report could not be updated"); return TreatmentOutcome::replaced; }
            note ("vocal treatment failed unexpectedly; the mastered file is unchanged");
            return TreatmentOutcome::skipped;
        }
    }

    PrivateImport files;
    juce::File input;
};
} // namespace apex::mobile
