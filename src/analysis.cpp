#include "stronghold/analysis.hpp"
#include "stronghold/covenant_bar_detection.hpp"
#include "stronghold/screen_rules.hpp"
#include <iterator>
#include <type_traits>
#include <utility>
namespace stronghold {
Analysis analyze_capture_archive(const fs::path& directory, OcrModels& models) {
    return analyze_capture(load_capture_archive(directory),models);
}

Analysis analyze_capture(LoadedCapture source, OcrModels& models) {
    Analysis result; result.source=std::move(source);
    const auto& frame=result.source.capture.frame;
    if(!supported_layout(frame.width,frame.height)) {
        result.reason=reason_name(RejectReason::UnsupportedDimensions);
        return result;
    }

    const ReferenceView view(frame);
    const auto observations=observe(view,models);
    auto classified=classify(observations);
    result.runtime_version=observations.runtime_version;
    result.model_sha256=observations.general_model.model_sha256;
    result.dictionary_sha256=observations.general_model.dictionary_sha256;
    result.evidence=std::move(classified.evidence);

    auto fields=std::visit([&](const auto& screen) -> std::optional<ParsedFields> {
        using Screen=std::decay_t<decltype(screen)>;
        if constexpr(std::is_same_v<Screen,OutOfGame>) {
            result.category=name(ScreenCategory::OutOfGame);
            result.reason=reason_name(screen.screen);
        } else if constexpr(std::is_same_v<Screen,Special>) {
            result.category=name(ScreenCategory::SpecialInGame);
            result.reason=reason_name(screen.view);
            result.special_view=name(screen.view);
        } else if constexpr(std::is_same_v<Screen,Rejected>) {
            result.category=name(ScreenCategory::Unknown);
            result.reason=reason_name(screen.reason);
        } else {
            result.category=name(ScreenCategory::OrdinaryInGame);
            if constexpr(std::is_same_v<Screen,BossCombat>) {
                result.reason=reason_name(screen.panorama ? OrdinaryReason::BossPanorama : OrdinaryReason::BossCombatStructure);
                result.damage_share=read_damage_share(view,models);
            } else
                result.reason=reason_name(std::is_same_v<Screen,OrdinaryRest> ? OrdinaryReason::RestAnchors : OrdinaryReason::CombatStructure);
            result.covenant_bar=observe_covenant_bar(frame);
            result.covenant_layers=read_covenant_layers(view,result.covenant_bar.rings,models);
            return parse_fields(screen,observations);
        }
        return std::nullopt;
    },classified.classification);

    if(fields) {
        const auto apply_field=[]<class T>(auto& output,Field<T>& field) {
            if(const auto* recognized=std::get_if<Recognized<T>>(&field.result)) {
                output.status="recognized";
                if constexpr(std::is_same_v<T,Stage>) output.value=name(recognized->value);
                else output.value=recognized->value;
            }
            output.reason=reason_name(field.reason);
            output.confidence=field.reading.confidence;
            output.raw_text=std::move(field.reading.text);
            output.model_sha256=std::move(field.model.model_sha256);
            output.dictionary_sha256=std::move(field.model.dictionary_sha256);
        };
        apply_field(result.stage,fields->stage);
        apply_field(result.remaining_time,fields->remaining_time);
        apply_field(result.round,fields->round);
        apply_field(result.funds,fields->funds);
        result.evidence.insert(result.evidence.end(),std::make_move_iterator(fields->evidence.begin()),
            std::make_move_iterator(fields->evidence.end()));
    }
    return result;
}
}
