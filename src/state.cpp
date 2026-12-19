#include "stronghold/state.hpp"
#include "stronghold/covenant_bar_detection.hpp"
#include <windows.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <charconv>
#include <fstream>
#include <limits>
#include <regex>
namespace stronghold {
namespace {
using namespace winrt::Windows::Data::Json;
constexpr size_t record_limit=2*1024*1024, metadata_limit=1024*1024;
[[noreturn]] void invalid(const char* field) { throw Error("state_invalid",std::string("Invalid or missing state field: ")+field); }
IJsonValue member(const JsonObject& o,const char* key,JsonValueType type) {
    const auto k=winrt::to_hstring(key);
    if(!o.HasKey(k)) invalid(key);
    auto v=o.GetNamedValue(k); if(v.ValueType()!=type) invalid(key); return v;
}
std::string text(const JsonObject& o,const char* key) { return winrt::to_string(member(o,key,JsonValueType::String).GetString()); }
JsonObject object(const JsonObject& o,const char* key) { return member(o,key,JsonValueType::Object).GetObject(); }
bool boolean(const JsonObject& o,const char* key) { return member(o,key,JsonValueType::Boolean).GetBoolean(); }
double number(const JsonObject& o,const char* key) {
    double n=member(o,key,JsonValueType::Number).GetNumber(); if(!std::isfinite(n)) invalid(key); return n;
}
void timestamp(const std::string& s) {
    if(s.size()!=24 || s[4]!='-' || s[7]!='-' || s[10]!='T' || s[13]!=':' || s[16]!=':' || s[19]!='.' || s[23]!='Z') invalid("timestamp");
    for(size_t i=0;i<s.size();++i) if(i!=4&&i!=7&&i!=10&&i!=13&&i!=16&&i!=19&&i!=23&&(s[i]<'0'||s[i]>'9')) invalid("timestamp");
    auto n=[&](size_t i,size_t count){return std::stoi(s.substr(i,count));};
    std::chrono::year_month_day date{std::chrono::year{n(0,4)},std::chrono::month{static_cast<unsigned>(n(5,2))},std::chrono::day{static_cast<unsigned>(n(8,2))}};
    if(!date.ok()||n(0,4)<1||n(11,2)>23||n(14,2)>59||n(17,2)>59) invalid("timestamp");
}
void digest(const std::string& s) {
    if(s.empty()) return;
    if(s.size()!=64 || s.find_first_not_of("0123456789abcdef")!=std::string::npos) invalid("sha256");
}
std::uint64_t decimal(const JsonObject& o,const char* key) {
    const auto value=text(o,key);
    std::uint64_t n=0;
    const auto parsed=std::from_chars(value.data(),value.data()+value.size(),n);
    if(value.empty()||parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size()) invalid(key);
    return n;
}
int package_frame_index(const JsonObject& o) {
    const auto index=number(o,"frame_index");
    if(std::trunc(index)!=index||index<1||index>999999) invalid("frame_index");
    return static_cast<int>(index);
}
std::int64_t package_source_time(const JsonObject& o) {
    const auto time=decimal(o,"source_time_100ns");
    if(time>INT64_MAX) invalid("source_time_100ns");
    return static_cast<std::int64_t>(time);
}
std::optional<std::int64_t> wgc_source_time(const JsonObject& metadata) {
    auto source_frame=object(metadata,"source_frame");
    if(text(source_frame,"clock")!="qpc"||text(source_frame,"unit")!="100ns"||!source_frame.HasKey(L"time")) invalid("source_frame");
    if(source_frame.GetNamedValue(L"time").ValueType()==JsonValueType::Null) return std::nullopt;
    const auto ticks=decimal(source_frame,"time");
    if(ticks==0||ticks>INT64_MAX) invalid("source_frame.time");
    return static_cast<std::int64_t>(ticks);
}
void validate_source(const WgcRecordSource& source,const JsonObject& m) {
    if(source.frame_id.empty()||!source.directory.is_absolute()) invalid("source/id");
    timestamp(source.request_start); timestamp(source.request_end);
    if(source.request_end<source.request_start) invalid("request_end");
    if(number(m,"schema_version")!=2||text(m,"frame_id")!=source.frame_id||text(m,"request_start")!=source.request_start||
       text(m,"request_end")!=source.request_end||text(object(m,"raw"),"path")!="raw.png") invalid("source linkage");
    (void)wgc_source_time(m);
    auto window=object(m,"window");
    auto hwnd=number(window,"hwnd"),pid=number(window,"pid");
    if(std::trunc(hwnd)!=hwnd||hwnd<0||hwnd>9007199254740991.0||std::trunc(pid)!=pid||pid<0||pid>UINT32_MAX||!window.HasKey(L"process_created")) invalid("source identity");
    if(window.GetNamedValue(L"process_created").ValueType()!=JsonValueType::Null) decimal(window,"process_created");
}
void validate_source(const PackageFrameSource& source,const JsonObject& metadata) {
    static const std::regex id_pattern(R"(arkocr-[0-9]{8}T[0-9]{6}Z-[0-9a-f]{12})");
    if(!std::regex_match(source.package_id,id_pattern)) invalid("package_id");
    if(!source.package_directory.is_absolute()) invalid("package_directory");
    timestamp(source.captured_at);
    const auto frame=object(metadata,"frame");
    const auto format=text(metadata,"source_format");
    if((format!="arkocr-package/2"&&format!="arkocr-package/3")||text(object(metadata,"manifest"),"schema")!=format||
       package_frame_index(metadata)!=source.frame_index||
       text(object(metadata,"manifest"),"package_id")!=source.package_id||number(frame,"index")!=source.frame_index||
       text(frame,"captured_at_utc")!=source.captured_at||package_source_time(frame)!=source.source_time_100ns)
        invalid("source linkage");
}
constexpr std::array covenant_alignments{CovenantBarAlignment::LeftAligned,CovenantBarAlignment::RightAligned,
    CovenantBarAlignment::Between,CovenantBarAlignment::Fits};
constexpr std::array covenant_reasons{CovenantBarReason::Recognized,CovenantBarReason::ScreenNotSupported,
    CovenantBarReason::UnsupportedLayout,CovenantBarReason::NoRings,CovenantBarReason::LatticeMismatch,
    CovenantBarReason::PartialRingMismatch,CovenantBarReason::MissingLatticeRing,CovenantBarReason::UnalignedEnd};
void validate_covenant_bar(const CovenantBarObservation& bar,const std::string& category) {
    const auto& centers=bar.rings.full_centers;
    if(category!="ordinary_in_game"&&bar.reason!=CovenantBarReason::ScreenNotSupported) invalid("covenant_bar.reason");
    if(bar.reason==CovenantBarReason::ScreenNotSupported||bar.reason==CovenantBarReason::UnsupportedLayout) {
        if(!centers.empty()||bar.rings.partial_left||bar.rings.partial_right) invalid("covenant_bar.rings");
        if(bar.lattice_x) invalid("covenant_bar.lattice_x");
        if(bar.alignment) invalid("covenant_bar.alignment");
        return;
    }
    for(std::size_t i=0;i<centers.size();++i)
        if(!std::isfinite(centers[i])||centers[i]<0||centers[i]>1920||(i>0&&centers[i]<=centers[i-1])) invalid("covenant_bar.rings");
    const auto expected=classify_covenant_bar(bar.rings);
    if(bar.reason!=expected.reason) invalid("covenant_bar.reason");
    if(bar.alignment!=expected.alignment) invalid("covenant_bar.alignment");
    if(bar.lattice_x!=expected.lattice_x) invalid("covenant_bar.lattice_x");
}
constexpr std::array covenant_layers_reasons{CovenantLayersReason::CountDigits,CovenantLayersReason::TemporaryDigits,
    CovenantLayersReason::UnreadableName,CovenantLayersReason::NoCount,CovenantLayersReason::UnreadableCount};
void validate_covenant_layers(const std::vector<CovenantLayers>& layers,const CovenantRingRow& rings) {
    // Records saved before recognizer v17 have rings but no layers.
    if(layers.empty()) return;
    if(layers.size()!=rings.full_centers.size()) invalid("covenant_layers");
    for(std::size_t i=0;i<layers.size();++i) {
        const auto& entry=layers[i];
        if(entry.center!=rings.full_centers[i]) invalid("covenant_layers.center");
        for(const double confidence : {entry.name_confidence,entry.count_confidence})
            if(!std::isfinite(confidence)||confidence<0||confidence>1) invalid("covenant_layers.confidence");
        // At most one of the two counts is read, and only with its own reason.
        const auto check=[&](const std::optional<int>& value,CovenantLayersReason reason,const char* field) {
            const bool recognized=entry.reason==reason;
            if(recognized!=value.has_value()||(recognized&&(*value<0||*value>999||std::to_string(*value)!=entry.count_text||entry.name.empty()))) invalid(field);
        };
        check(entry.layers,CovenantLayersReason::CountDigits,"covenant_layers.layers");
        check(entry.layers_with_temporary,CovenantLayersReason::TemporaryDigits,"covenant_layers.layers_with_temporary");
    }
}
void validate_damage_share(const std::vector<DamageShare>& rows,const std::string& category) {
    if(rows.empty()) return;
    if(rows.size()>3||category!="ordinary_in_game") invalid("damage_share");
    for(const auto& row : rows) {
        if(!std::isfinite(row.confidence)||row.confidence<0||row.confidence>1) invalid("damage_share.confidence");
        const bool recognized=row.reason==DamageShareReason::PercentDigits;
        if(recognized!=row.percent.has_value()||(recognized&&(*row.percent<0||*row.percent>100||std::to_string(*row.percent)!=row.text))) invalid("damage_share.percent");
    }
}
void validate(const StateRecord& r) {
    if(r.id.empty()) invalid("id");
    if(r.observation_status!="historical") invalid("observation_status");
    timestamp(r.saved_at);
    if(r.category!="unknown"&&r.category!="ordinary_in_game"&&r.category!="out_of_game"&&r.category!="special_in_game") invalid("category");
    if(r.category=="special_in_game") {
        if(r.special_view!="covenant_overlay" && r.special_view!="role_skill_overlay") invalid("special_view");
    } else if(!r.special_view.empty()) invalid("special_view");
    if(r.recognizer_version.empty()||r.reason.empty()) invalid("recognizer/reason");
    if(r.category!="unknown" && (r.model_sha256.empty()||r.dictionary_sha256.empty()||r.runtime_version.empty())) invalid("classifier provenance");
    const auto& round=r.round;
    digest(round.model_sha256); digest(round.dictionary_sha256);
    if(!std::isfinite(round.confidence)||round.confidence<0||round.confidence>1||round.reason.empty()) invalid("round.confidence/reason");
    if(round.status=="recognized") {
        if(!round.value||*round.value<1||*round.value>99||round.model_sha256.empty()||round.dictionary_sha256.empty()||
           r.runtime_version.empty()||r.category!="ordinary_in_game") invalid("round.recognized");
    } else if(round.status!="unknown"||round.value) invalid("round.status/value");
    digest(r.model_sha256); digest(r.dictionary_sha256); digest(r.funds.model_sha256); digest(r.funds.dictionary_sha256);
    const auto& timer=r.remaining_time;
    digest(timer.model_sha256); digest(timer.dictionary_sha256);digest(r.stage.model_sha256);digest(r.stage.dictionary_sha256);
    if(!std::isfinite(timer.confidence)||timer.confidence<0||timer.confidence>1||timer.reason.empty()) invalid("remaining_time.confidence/reason");
    if(timer.status=="recognized") {
        if(!timer.value||*timer.value<0||*timer.value>999||timer.model_sha256.empty()||timer.dictionary_sha256.empty()||r.runtime_version.empty()||r.category!="ordinary_in_game") invalid("remaining_time.recognized");
    } else if(timer.status!="unknown"||timer.value) invalid("remaining_time.status/value");
    const auto& phase=r.stage;
    if(!std::isfinite(phase.confidence)||phase.confidence<0||phase.confidence>1||phase.reason.empty()) invalid("stage.confidence/reason");
    if(phase.status=="recognized") {
        if(!phase.value||(*phase.value!="rest"&&*phase.value!="combat"&&*phase.value!="waiting")||phase.model_sha256.empty()||phase.dictionary_sha256.empty()||r.runtime_version.empty()||r.category!="ordinary_in_game") invalid("stage.recognized");
    } else if(phase.status!="unknown"||phase.value) invalid("stage.status/value");
    const auto& f=r.funds;
    if(!std::isfinite(f.confidence)||f.confidence<0||f.confidence>1||f.reason.empty()) invalid("funds.confidence/reason");
    if(f.status=="recognized") {
        if(!f.value||*f.value<0||f.model_sha256.empty()||f.dictionary_sha256.empty()||r.runtime_version.empty()||r.category!="ordinary_in_game") invalid("funds.recognized");
    } else if(f.status!="unknown"||f.value) invalid("funds.status/value");
    validate_covenant_bar(r.covenant_bar,r.category);
    validate_covenant_layers(r.covenant_layers,r.covenant_bar.rings);
    validate_damage_share(r.damage_share,r.category);
    if(r.source_metadata_json.size()>metadata_limit) throw Error("state_resource_limit","Source metadata exceeds limit");
    const auto metadata=JsonObject::Parse(winrt::hstring(wide(r.source_metadata_json)));
    std::visit([&](const auto& source) { validate_source(source,metadata); },r.source);
}
std::string serialize_source(const WgcRecordSource& source) {
    return "{\"kind\":\"wgc_record\",\"frame_id\":"+quote_json(source.frame_id)+
        ",\"directory\":"+quote_json(utf8(source.directory.wstring()))+
        ",\"request_start\":"+quote_json(source.request_start)+",\"request_end\":"+quote_json(source.request_end);
}
std::string serialize_source(const PackageFrameSource& source) {
    return "{\"kind\":\"package_frame\",\"package_id\":"+quote_json(source.package_id)+
        ",\"frame_index\":"+std::to_string(source.frame_index)+",\"captured_at\":"+quote_json(source.captured_at)+
        ",\"source_time_100ns\":"+quote_json(std::to_string(source.source_time_100ns))+
        ",\"package_directory\":"+quote_json(utf8(source.package_directory.wstring()));
}
std::string serialize(const StateRecord& r) {
    // All observations share this snapshot's immutable frame/source linkage.
    auto extra=[&](const auto& observation,const std::string& value) {
        return "{\"status\":"+quote_json(observation.status)+",\"value\":"+value+",\"confidence\":"+std::to_string(observation.confidence)+",\"reason\":"+quote_json(observation.reason)+",\"raw_text\":"+quote_json(observation.raw_text)+",\"model_sha256\":"+quote_json(observation.model_sha256)+",\"dictionary_sha256\":"+quote_json(observation.dictionary_sha256)+"}";
    };
    const auto source=std::visit([](const auto& value) { return serialize_source(value); },r.source);
    std::string s="{\"schema_version\":3,\"id\":"+quote_json(r.id)+",\"saved_at\":"+quote_json(r.saved_at)+
        ",\"observation_status\":\"historical\",\"source\":"+source+",\"metadata_json\":"+quote_json(r.source_metadata_json)+
        "},\"category\":"+quote_json(r.category)+",\"special_view\":"+quote_json(r.special_view)+",\"reason\":"+quote_json(r.reason)+
        ",\"recognizer_version\":"+quote_json(r.recognizer_version)+",\"runtime_version\":"+quote_json(r.runtime_version)+
        ",\"model_sha256\":"+quote_json(r.model_sha256)+",\"dictionary_sha256\":"+quote_json(r.dictionary_sha256);
    s+=",\"round\":"+extra(r.round,r.round.value?std::to_string(*r.round.value):"null");
    s+=",\"funds\":"+extra(r.funds,r.funds.value?std::to_string(*r.funds.value):"null");
    s+=",\"stage\":"+extra(r.stage,r.stage.value?quote_json(*r.stage.value):"null")+",\"remaining_time_unit\":\"seconds\",\"remaining_time\":"+extra(r.remaining_time,r.remaining_time.value?std::to_string(*r.remaining_time.value):"null")+",\"covenant_bar\":"+covenant_bar_json(r.covenant_bar)+
        // A record saved before v17 has rings but no layers; keep the key absent.
        (r.covenant_layers.empty()&&!r.covenant_bar.rings.full_centers.empty() ? std::string{} :
            ",\"covenant_layers\":"+covenant_layers_json(r.covenant_layers))+
        // Only a boss fight with the panel shown has rows; records before v19 never have the key.
        (r.damage_share.empty() ? std::string{} : ",\"damage_share\":"+damage_share_json(r.damage_share))+",\"evidence\":[";
    for(size_t i=0;i<r.evidence.size();++i) {if(i)s+=',';s+=quote_json(r.evidence[i]);} return s+"]}";
}
CovenantBarObservation read_covenant_bar(const JsonObject& o) {
    CovenantBarObservation result;
    // Records saved before recognizer v12 carry no covenant bar: detection did not run.
    if(!o.HasKey(L"covenant_bar")) return result;
    const auto bar=object(o,"covenant_bar");
    const auto reason=text(bar,"reason");
    const auto known_reason=std::find_if(covenant_reasons.begin(),covenant_reasons.end(),[&](auto value){return reason==reason_name(value);});
    if(known_reason==covenant_reasons.end()) invalid("covenant_bar.reason");
    result.reason=*known_reason;
    if(!bar.HasKey(L"alignment")||!bar.HasKey(L"lattice_x")) invalid("covenant_bar");
    if(bar.GetNamedValue(L"alignment").ValueType()!=JsonValueType::Null) {
        const auto alignment=text(bar,"alignment");
        const auto known=std::find_if(covenant_alignments.begin(),covenant_alignments.end(),[&](auto value){return alignment==name(value);});
        if(known==covenant_alignments.end()) invalid("covenant_bar.alignment");
        result.alignment=*known;
    }
    if(bar.GetNamedValue(L"lattice_x").ValueType()!=JsonValueType::Null) result.lattice_x=number(bar,"lattice_x");
    const auto rings=object(bar,"rings");
    for(auto item:member(rings,"full_centers",JsonValueType::Array).GetArray()) {
        if(item.ValueType()!=JsonValueType::Number) invalid("covenant_bar.rings");
        result.rings.full_centers.push_back(item.GetNumber());
    }
    result.rings.partial_left=boolean(rings,"partial_left");
    result.rings.partial_right=boolean(rings,"partial_right");
    return result;
}
std::vector<CovenantLayers> read_covenant_layers(const JsonObject& o,const CovenantRingRow& rings) {
    std::vector<CovenantLayers> result;
    if(!o.HasKey(L"covenant_layers")) return result;
    for(auto item:member(o,"covenant_layers",JsonValueType::Array).GetArray()) {
        if(item.ValueType()!=JsonValueType::Object) invalid("covenant_layers");
        const auto entry=item.GetObject();
        CovenantLayers layers{number(entry,"center"),text(entry,"name"),number(entry,"name_confidence"),{},{},
            text(entry,"count_text"),number(entry,"count_confidence")};
        const auto count=[&](const char* field) {
            const auto value=number(entry,field);
            if(std::trunc(value)!=value||value<0||value>INT_MAX) invalid((std::string("covenant_layers.")+field).c_str());
            return static_cast<int>(value);
        };
        if(!entry.HasKey(L"layers")) invalid("covenant_layers.layers");
        if(entry.GetNamedValue(L"layers").ValueType()!=JsonValueType::Null) layers.layers=count("layers");
        // Written only when read, so records from before recognizer v20 keep their bytes.
        if(entry.HasKey(L"layers_with_temporary")) layers.layers_with_temporary=count("layers_with_temporary");
        const auto reason=text(entry,"reason");
        const auto known=std::find_if(covenant_layers_reasons.begin(),covenant_layers_reasons.end(),[&](auto value){return reason==reason_name(value);});
        if(known==covenant_layers_reasons.end()) invalid("covenant_layers.reason");
        layers.reason=*known;
        result.push_back(std::move(layers));
    }
    // Only a record without the key may have rings and no layers.
    if(result.size()!=rings.full_centers.size()) invalid("covenant_layers");
    return result;
}
std::vector<DamageShare> read_damage_share(const JsonObject& o) {
    std::vector<DamageShare> result;
    if(!o.HasKey(L"damage_share")) return result;
    for(auto item:member(o,"damage_share",JsonValueType::Array).GetArray()) {
        if(item.ValueType()!=JsonValueType::Object) invalid("damage_share");
        const auto entry=item.GetObject();
        DamageShare row{{},text(entry,"text"),number(entry,"confidence")};
        if(!entry.HasKey(L"percent")) invalid("damage_share.percent");
        if(entry.GetNamedValue(L"percent").ValueType()!=JsonValueType::Null) {
            const auto value=number(entry,"percent");
            if(std::trunc(value)!=value||value<0||value>100) invalid("damage_share.percent");
            row.percent=static_cast<int>(value);
        }
        const auto reason=text(entry,"reason");
        if(reason==reason_name(DamageShareReason::PercentDigits)) row.reason=DamageShareReason::PercentDigits;
        else if(reason==reason_name(DamageShareReason::UnreadablePercent)) row.reason=DamageShareReason::UnreadablePercent;
        else invalid("damage_share.reason");
        result.push_back(std::move(row));
    }
    // An empty panel is written without the key.
    if(result.empty()) invalid("damage_share");
    return result;
}
StateRecord parse(const std::string& content) {
    try {
        auto o=JsonObject::Parse(winrt::hstring(wide(content)));
        if(number(o,"schema_version")!=3) throw Error("state_version","Only state schema 3 is supported");
        StateRecord r;
        r.id=text(o,"id");r.saved_at=text(o,"saved_at");r.observation_status=text(o,"observation_status");
        const auto source=object(o,"source");
        const auto kind=text(source,"kind");
        if(kind=="wgc_record") {
            r.source=WgcRecordSource{text(source,"frame_id"),text(source,"request_start"),text(source,"request_end"),
                wide(text(source,"directory"))};
        } else if(kind=="package_frame") {
            r.source=PackageFrameSource{text(source,"package_id"),text(source,"captured_at"),package_frame_index(source),
                package_source_time(source),wide(text(source,"package_directory"))};
        } else invalid("source.kind");
        r.source_metadata_json=text(source,"metadata_json");
        r.category=text(o,"category");r.special_view=text(o,"special_view");r.reason=text(o,"reason");r.recognizer_version=text(o,"recognizer_version");r.runtime_version=text(o,"runtime_version");r.model_sha256=text(o,"model_sha256");r.dictionary_sha256=text(o,"dictionary_sha256");
        if(text(o,"remaining_time_unit")!="seconds") invalid("remaining_time_unit");
        auto read_observation=[&](const char* key,auto& target) {
            auto field=object(o,key);target.status=text(field,"status");target.confidence=number(field,"confidence");target.reason=text(field,"reason");target.raw_text=text(field,"raw_text");target.model_sha256=text(field,"model_sha256");target.dictionary_sha256=text(field,"dictionary_sha256");
            if(!field.HasKey(L"value")) invalid(key);
            return field;
        };
        auto round=read_observation("round",r.round);
        if(round.GetNamedValue(L"value").ValueType()!=JsonValueType::Null) {
            const auto n=number(round,"value");
            if(std::trunc(n)!=n||n<1||n>99) invalid("round.value");
            r.round.value=static_cast<int>(n);
        }
        auto f=read_observation("funds",r.funds);
        auto v=f.GetNamedValue(L"value");
        if(v.ValueType()!=JsonValueType::Null) {
            double n=number(f,"value");if(std::trunc(n)!=n||n<0||n>INT_MAX) invalid("funds.value");r.funds.value=static_cast<int>(n);
        }
        auto stage=read_observation("stage",r.stage);
        if(stage.GetNamedValue(L"value").ValueType()!=JsonValueType::Null) r.stage.value=text(stage,"value");
        auto timer=read_observation("remaining_time",r.remaining_time);
        if(timer.GetNamedValue(L"value").ValueType()!=JsonValueType::Null) {
            double n=number(timer,"value");if(std::trunc(n)!=n||n<0||n>999) invalid("remaining_time.value");r.remaining_time.value=static_cast<int>(n);
        }
        r.covenant_bar=read_covenant_bar(o);
        r.covenant_layers=read_covenant_layers(o,r.covenant_bar.rings);
        r.damage_share=read_damage_share(o);
        for(auto item:member(o,"evidence",JsonValueType::Array).GetArray()) {if(item.ValueType()!=JsonValueType::String) invalid("evidence");r.evidence.push_back(winrt::to_string(item.GetString()));}
        validate(r);return r;
    } catch(const winrt::hresult_error&) {throw Error("state_invalid","Malformed or inconsistent state JSON");}
      catch(const Error& e) {if(e.code=="utf8") throw Error("state_invalid","State JSON is not UTF-8");throw;}
}
}
std::string state_record_json(const StateRecord& record) { auto content=serialize(record); if(content.size()>record_limit) throw Error("state_resource_limit","State exceeds size limit"); parse(content); return content; }
fs::path save_state_record(const Analysis& a,const fs::path& output) {
    if(a.source.directory.empty()) invalid("source.directory");
    StateRecord r;r.id=unique_id();r.saved_at=utc_now();r.source_metadata_json=a.source.metadata_json;
    const auto directory=fs::absolute(a.source.directory);
    const auto& capture=a.source.capture;
    if(const auto& frame=a.source.package_frame) {
        r.source=PackageFrameSource{frame->package_id,capture.requested_at,frame->index,capture.frame.source_time_100ns,directory};
    } else {
        r.source=WgcRecordSource{a.source.id,capture.requested_at,capture.completed_at,directory};
    }
    r.category=a.category;r.special_view=a.special_view;r.reason=a.reason;r.recognizer_version=a.recognizer_version;r.runtime_version=a.runtime_version;r.model_sha256=a.model_sha256;r.dictionary_sha256=a.dictionary_sha256;r.evidence=a.evidence;r.funds=a.funds;r.stage=a.stage;r.remaining_time=a.remaining_time;
    r.round=a.round;r.covenant_bar=a.covenant_bar;r.covenant_layers=a.covenant_layers;r.damage_share=a.damage_share;
    if(r.covenant_layers.size()!=r.covenant_bar.rings.full_centers.size()) invalid("covenant_layers");
    // Reuse the public-load validation contract before any filesystem mutation.
    const auto content=serialize(r);if(content.size()>record_limit) throw Error("state_resource_limit","State exceeds size limit");parse(content);
    std::error_code ec;fs::create_directories(output,ec);if(ec) throw Error("state_io","Cannot create state output directory");
    const auto file=fs::absolute(output)/wide(r.id+".json"),temp=fs::absolute(output)/wide("."+r.id+".tmp");
    HANDLE h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE) throw Error("state_io","Cannot create unique state temporary file");
    DWORD written=0;const bool ok=WriteFile(h,content.data(),static_cast<DWORD>(content.size()),&written,nullptr)&&written==content.size()&&FlushFileBuffers(h);
    CloseHandle(h);
    if(!ok) {fs::remove(temp,ec);throw Error("state_io","Cannot durably write state temporary file");}
    // MoveFileEx without REPLACE_EXISTING: a previous record can never be truncated.
    if(!MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH)) {fs::remove(temp,ec);throw Error("state_io","Cannot publish immutable state record");}
    return file;
}
StateRecord load_state_record(const fs::path& file) {
    std::error_code ec;auto status=fs::symlink_status(file,ec);
    if(ec||!fs::exists(status)) throw Error("state_missing","State record missing or inaccessible");
    auto attrs=GetFileAttributesW(file.c_str());
    if(!fs::is_regular_file(status)||attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT)) throw Error("state_path","State must be a regular file without reparse points");
    auto size=fs::file_size(file,ec);if(ec) throw Error("state_io","Cannot determine state size");
    if(size>record_limit) throw Error("state_resource_limit","State exceeds size limit");
    std::ifstream in(file,std::ios::binary);if(!in) throw Error("state_io","Cannot open state record");std::string content(record_limit+1,'\0');in.read(content.data(),static_cast<std::streamsize>(content.size()));content.resize(static_cast<size_t>(in.gcount()));
    if(content.size()>record_limit) throw Error("state_resource_limit","State exceeds size limit");
    if(in.bad()||(!in.eof()&&in.fail())) throw Error("state_io","Cannot read state record");
    return parse(content);
}
std::optional<std::int64_t> source_time_100ns(const StateRecord& record) {
    if(const auto* source=std::get_if<PackageFrameSource>(&record.source)) return source->source_time_100ns;
    try {
        if(record.source_metadata_json.size()>metadata_limit) throw Error("state_resource_limit","Source metadata exceeds limit");
        const auto metadata=JsonObject::Parse(winrt::hstring(wide(record.source_metadata_json)));
        return wgc_source_time(metadata);
    } catch(const winrt::hresult_error&) {
        throw Error("state_invalid","Malformed or inconsistent state JSON");
    } catch(const Error& e) {
        if(e.code=="utf8") throw Error("state_invalid","State JSON is not UTF-8");
        throw;
    }
}
}
