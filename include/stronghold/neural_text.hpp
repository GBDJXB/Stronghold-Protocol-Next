#pragma once
#include "stronghold/recognition.hpp"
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
    TextObservation read(const Frame& frame, int x, int y, int width, int height);
    std::string runtime_version, model_sha256, dictionary_sha256;
private:
    struct Impl; std::unique_ptr<Impl> impl;
};
// Owns one recognizer per model, each loaded on first use from a caller-supplied MAA installation root.
class OcrModels {
public:
    explicit OcrModels(fs::path maa_root);
    NeuralTextRecognizer& general();     // TextModel::General
    NeuralTextRecognizer& characters();  // TextModel::Characters
private:
    fs::path maa_root;
    std::unique_ptr<NeuralTextRecognizer> general_model, characters_model;
};
}
