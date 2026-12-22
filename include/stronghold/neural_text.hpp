#pragma once
#include "stronghold/recognition.hpp"
#include <functional>
#include <memory>
namespace stronghold {
struct TextObservation { std::string text; double confidence = 0; };
enum class TextModel { General, Characters };
// Loads an external MAA recognition model; caller supplies trusted installation root.
class NeuralTextRecognizer {
public:
    explicit NeuralTextRecognizer(const fs::path& maa_root, TextModel model = TextModel::General);
    ~NeuralTextRecognizer();
    NeuralTextRecognizer(const NeuralTextRecognizer&) = delete;
    NeuralTextRecognizer& operator=(const NeuralTextRecognizer&) = delete;
    // Safe to call from several threads at once.
    TextObservation read(const Frame& frame, int x, int y, int width, int height);
    std::string runtime_version, model_sha256, dictionary_sha256;
private:
    struct Impl; std::unique_ptr<Impl> impl;
};
// Owns one recognizer per model, each loaded on first use from a caller-supplied MAA installation root.
// Loading is not synchronized: load a model before reading with it inside for_each_read.
class OcrModels {
public:
    // Batch callers run several processes and keep one read at a time; a live caller trades cores for latency.
    explicit OcrModels(fs::path maa_root, int parallel_reads = 1);
    NeuralTextRecognizer& general();     // TextModel::General
    NeuralTextRecognizer& characters();  // TextModel::Characters
    // Calls read(0) .. read(count-1) in any order, up to parallel_reads at once, and returns when all calls
    // have ended. If calls throw, the remaining indexes may be skipped and one of the exceptions is rethrown.
    void for_each_read(std::size_t count, const std::function<void(std::size_t)>& read) const;
private:
    fs::path maa_root;
    int parallel_reads;
    std::unique_ptr<NeuralTextRecognizer> general_model, characters_model;
};
}
