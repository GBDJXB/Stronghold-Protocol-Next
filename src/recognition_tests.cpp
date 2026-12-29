#include "stronghold/recognition.hpp"
#include "stronghold/analysis.hpp"
#include "stronghold/covenant_bar_detection.hpp"
#include "stronghold/observation.hpp"
#include "stronghold/state.hpp"
#include <cstdlib>
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>

namespace stronghold {
namespace {
void test_parallel_reads() {
    for(const int parallel_reads : {1,4}) {
        const OcrModels models({},parallel_reads);
        for(const std::size_t count : {0,1,3,50}) {
            std::vector<std::atomic<int>> calls(count);
            models.for_each_read(count,[&](std::size_t index){++calls[index];});
            if(!std::all_of(calls.begin(),calls.end(),[](const auto& n){return n==1;}))
                throw Error("test_failed","Parallel reads did not visit every index once");
        }
        std::atomic<int> active{0};
        bool rethrown=false;
        try {
            models.for_each_read(50,[&](std::size_t index) {
                ++active;
                if(index==7) { --active; throw Error("synthetic_read","read failed"); }
                --active;
            });
        } catch(const Error& e) { rethrown=e.code=="synthetic_read"; }
        if(!rethrown || active!=0) throw Error("test_failed","Parallel reads lost a failure or left a read running");
    }
    // Each call waits for the other three, so this finishes only when four reads run at once.
    std::barrier meet(4);
    OcrModels({},4).for_each_read(4,[&](std::size_t){meet.arrive_and_wait();});
    bool rejected=false;
    try { OcrModels({},0); } catch(const Error& e) { rejected=e.code=="invalid_argument"; }
    if(!rejected) throw Error("test_failed","Zero parallel reads was accepted");
    std::cout << "recognition: parallel reads visit, overlap and failure passed\n";
}

void test_development_fields() {
    // Static because 64 KB per path overflows the 1 MB stack.
    static wchar_t win_package[32768]{}, loss_package[32768]{}, resumed_package[32768]{}, two_boss_package[32768]{}, dark_package[32768]{}, tall_package[32768]{}, squad_package[32768]{}, choice_package[32768]{}, maa[32768]{};
    const bool has_win=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_WIN_PACKAGE",win_package,32768)!=0;
    const bool has_loss=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_LOSS_PACKAGE",loss_package,32768)!=0;
    const bool has_resumed=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_RESUMED_PACKAGE",resumed_package,32768)!=0;
    // A 1920x1200 match with temporary 乌萨斯 layers and both boss fights.
    const bool has_two_boss=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_TWO_BOSS_PACKAGE",two_boss_package,32768)!=0;
    // A loss on a dark map, with covenant panels open in rest and closing in combat.
    const bool has_dark=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_DARK_PACKAGE",dark_package,32768)!=0;
    // A 1920x1200 win. Its settlement page is 60 pixels lower than at 16:9.
    const bool has_tall=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_TALL_PACKAGE",tall_package,32768)!=0;
    // The custom squad pages outside a match.
    const bool has_squad=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_SQUAD_PACKAGE",squad_package,32768)!=0;
    // A win with a command choice page in rest and the role skill panel open in combat.
    const bool has_choice=GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_CHOICE_PACKAGE",choice_package,32768)!=0;
    if(!has_win && !has_loss && !has_resumed && !has_two_boss && !has_dark && !has_tall && !has_squad && !has_choice) return;
    if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
    OcrModels models(maa);
    struct CountdownSample { int frame_index, seconds; };
    constexpr CountdownSample win_samples[]={{494,111},{337,115},{342,100},{395,101},{438,113},{212,80},{60,25}};
    constexpr CountdownSample tall_samples[]={{852,116},{859,101}};
    constexpr CountdownSample loss_samples[]={{38,35},{108,19}};
    constexpr CountdownSample resumed_samples[]={{359,111},{573,111},{358,113},{750,49}};
    struct StageSample { int frame_index; bool completed; };
    constexpr StageSample win_stages[]={{320,true},{86,true},{200,false},{273,false},{451,false}};
    constexpr StageSample loss_stages[]={{160,false}};
    constexpr StageSample resumed_stages[]={{359,false}};
    struct ScreenSample { int frame_index; const char* category; const char* reason; std::optional<int> funds; };
    constexpr const char* rest="stable_rest_text_anchors";
    constexpr const char* transition="unsupported_combat_transition_animation";
    const std::vector<ScreenSample> win_screens{
        {148,"unknown",transition,{}},{210,"unknown",transition,{}},{492,"unknown",transition,{}},
        {16,"unknown","insufficient_supported_text",{}},{509,"out_of_game","match_settlement_completed",{}},{87,"unknown","unsupported_result_overlay",{}},
        {123,"unknown",transition,{}},{276,"unknown","insufficient_supported_text",{}},
        {493,"ordinary_in_game","boss_bar_combat_control_and_playfield_structure",{}},
        {504,"ordinary_in_game","boss_bar_combat_control_and_playfield_structure",{}},
        {502,"unknown","unsupported_selected_operator",{}},{505,"unknown","unsupported_result_overlay",{}},
        {305,"special_in_game","covenant_panel_activation",{}},
        {118,"ordinary_in_game",rest,3},{228,"ordinary_in_game",rest,11},
        {456,"ordinary_in_game",rest,11},{485,"ordinary_in_game",rest,0},{471,"ordinary_in_game",rest,{}}};
    const std::vector<ScreenSample> loss_screens{
        {31,"unknown",transition,{}},{150,"unknown",transition,{}},{88,"unknown",transition,{}},
        {174,"out_of_game","match_settlement_interrupted",{}},{181,"out_of_game","match_settlement_interrupted",{}},
        {173,"unknown","insufficient_supported_text",{}},
        {85,"ordinary_in_game",rest,6},{149,"ordinary_in_game",rest,8}};
    const std::vector<ScreenSample> resumed_screens{
        {604,"unknown","insufficient_supported_text",{}},{711,"unknown","insufficient_supported_text",{}},
        {137,"special_in_game","role_skill_panel_heading",{}},{714,"special_in_game","role_skill_panel_heading",{}},
        {390,"unknown","unsupported_skill_targeting",{}},{750,"ordinary_in_game","boss_panorama_view_label",{}}};
    constexpr CountdownSample dark_samples[]={{89,45},{460,91},{464,83},{479,53},{501,9},{505,1},{506,0}};
    constexpr StageSample dark_stages[]={{314,false},{482,false}};
    const std::vector<ScreenSample> dark_screens{
        {283,"special_in_game","covenant_panel_activation",{}},{394,"special_in_game","covenant_panel_activation",{}},
        {487,"special_in_game","covenant_panel_activation",{}},
        {211,"unknown","insufficient_supported_text",{}},{277,"unknown","insufficient_supported_text",{}},
        {507,"unknown","unsupported_result_overlay",{}},{562,"out_of_game","match_settlement_interrupted",{}},
        {395,"ordinary_in_game",rest,2}};
    std::size_t stage_failures=0, stage_checks=0;
    const auto check_package=[&](const fs::path& package,const char* package_label,
        const auto& countdown_samples,const auto& stage_samples,const std::vector<ScreenSample>& screen_samples) {
        for(const auto& sample : screen_samples) {
            const auto observed=analyze_capture(load_arkocr_frame(package,sample.frame_index),models);
            if(observed.category!=sample.category || observed.reason!=sample.reason || observed.funds.value!=sample.funds)
                throw Error("test_failed",std::string("Development screen ")+package_label+" frame "+
                    std::to_string(sample.frame_index)+" got "+observed.category+"/"+observed.reason+" funds "+
                    (observed.funds.value ? std::to_string(*observed.funds.value) : "null")+"/"+observed.funds.reason);
        }
        std::cout << "recognition: development screens " << package_label << " frames "
            << screen_samples.size() << '/' << screen_samples.size() << " passed\n";
        for(const auto& [frame_index,seconds] : countdown_samples) {
            const auto observed=analyze_capture(load_arkocr_frame(package,frame_index),models);
            const auto& countdown=observed.remaining_time;
            if(observed.category!="ordinary_in_game" || countdown.status!="recognized" || countdown.value!=seconds)
                throw Error("test_failed",std::string("Development countdown ")+package_label+" frame "+std::to_string(frame_index)+
                    " expected "+std::to_string(seconds)+" seconds, got "+observed.category+"/"+countdown.status+
                    "/"+(countdown.value ? std::to_string(*countdown.value) : "null")+" (raw: "+countdown.raw_text+")");
        }
        std::cout << "recognition: development countdown " << package_label << " frames "
            << std::size(countdown_samples) << '/' << std::size(countdown_samples) << " passed\n";
        for(const auto& [frame_index,completed] : stage_samples) {
            const auto observed=analyze_capture(load_arkocr_frame(package,frame_index),models);
            const auto& stage=observed.stage;
            const bool matches=completed
                ? stage.status=="unknown" && !stage.value &&
                    stage.reason=="completed_enemy_progress_without_phase_anchor"
                : stage.status=="recognized" && stage.value=="combat";
            ++stage_checks;
            if(observed.category=="ordinary_in_game" && matches) continue;
            ++stage_failures;
            std::cerr << "Development stage " << package_label << " frame " << frame_index << " expected "
                << (completed ? "unknown/completed_enemy_progress_without_phase_anchor" : "recognized/combat")
                << ", got " << observed.category << '/' << stage.status << '/' << stage.value.value_or("null")
                << '/' << stage.reason << " (raw: " << stage.raw_text << ")\n";
        }
    };
    if(has_win) {
        const auto observed=analyze_capture(load_arkocr_frame(win_package,499),models);
        const std::vector<std::pair<std::string,std::optional<int>>> expected{
            {"莱塔尼亚",264},{"奥术",35},{"远见",10},{"绝技",{}},{"奇迹",26},{"卡西米尔",16},{"精准",0}};
        std::vector<std::pair<std::string,std::optional<int>>> read;
        for(const auto& entry : observed.covenant_layers) read.emplace_back(entry.name,entry.layers);
        if(read!=expected) throw Error("test_failed","Development covenant layers changed: "+covenant_layers_json(observed.covenant_layers));
        std::cout << "recognition: development covenant layers passed\n";
        OcrModels parallel(maa,4);
        const auto together=analyze_capture(load_arkocr_frame(win_package,499),parallel);
        if(together.evidence!=observed.evidence || together.covenant_layers!=observed.covenant_layers)
            throw Error("test_failed","Parallel reads changed the development boss frame");
        std::cout << "recognition: development parallel reads match serial reads passed\n";
    }
    if(has_win) check_package(win_package,"win package",win_samples,win_stages,win_screens);
    if(has_dark) check_package(dark_package,"dark package",dark_samples,dark_stages,dark_screens);
    const auto check_round=[&](const wchar_t* package,int frame_index,int expected) {
        const auto observed=analyze_capture(load_arkocr_frame(package,frame_index),models);
        if(observed.round.value!=expected)
            throw Error("test_failed","Development round frame "+std::to_string(frame_index)+" was not read as "+std::to_string(expected));
    };
    // Clear digits that the first round crop reads below .95.
    if(has_dark) for(const int frame_index : {158,187}) check_round(dark_package,frame_index,4);
    if(has_loss) for(const int frame_index : {24,30}) check_round(loss_package,frame_index,1);
    if(has_tall) {
        const std::vector<ScreenSample> tall_screens{
            {886,"unknown","insufficient_supported_text",{}},{887,"out_of_game","match_settlement_completed",{}},
            {890,"out_of_game","match_settlement_completed",{}},{891,"out_of_game","protocol_entry_text_anchors",{}}};
        check_package(tall_package,"tall package",tall_samples,std::array<StageSample,0>{},tall_screens);
    }
    if(has_squad) {
        const std::vector<ScreenSample> squad_screens{
            {43,"out_of_game","custom_squad_overview",{}},{50,"out_of_game","custom_squad_overview",{}},
            {44,"out_of_game","custom_squad_slots",{}},{62,"out_of_game","custom_squad_slots",{}},
            {45,"out_of_game","custom_squad_operators",{}},{47,"out_of_game","custom_squad_operators",{}},
            {5,"unknown","insufficient_supported_text",{}},{49,"unknown","unsupported_loading_feedback",{}},
            {42,"out_of_game","protocol_entry_text_anchors",{}}};
        check_package(squad_package,"squad package",std::array<CountdownSample,0>{},std::array<StageSample,0>{},squad_screens);
    }
    if(has_choice) {
        const std::vector<ScreenSample> choice_screens{
            {862,"unknown","insufficient_supported_text",{}},{876,"unknown","insufficient_supported_text",{}},
            {873,"unknown","insufficient_supported_text",{}},
            {404,"special_in_game","role_skill_panel_heading",{}},{405,"special_in_game","role_skill_panel_heading",{}},
            {762,"special_in_game","role_skill_panel_heading",{}},{443,"special_in_game","role_skill_panel_heading",{}},
            {445,"ordinary_in_game",rest,0},{1060,"ordinary_in_game",rest,0}};
        check_package(choice_package,"choice package",std::array<CountdownSample,0>{},std::array<StageSample,0>{},choice_screens);
    }
    if(has_loss) check_package(loss_package,"loss package",loss_samples,loss_stages,loss_screens);
    if(has_resumed) {
        check_package(resumed_package,"resumed package",resumed_samples,resumed_stages,resumed_screens);
        // Boss frames: before the panel opens, two separated ones, and a lone zero the text model reads as a letter.
        const std::vector<std::pair<int,std::vector<std::optional<int>>>> shares{
            {718,{}},{737,{18,15,8}},{748,{24,21,11}},{750,{25,22,12}},{720,{{},{},{}}}};
        for(const auto& [frame_index,expected] : shares) {
            const auto observed=analyze_capture(load_arkocr_frame(resumed_package,frame_index),models);
            std::vector<std::optional<int>> read;
            for(const auto& row : observed.damage_share) read.push_back(row.percent);
            if(read!=expected) throw Error("test_failed","Development damage share frame "+std::to_string(frame_index)+
                " changed: "+damage_share_json(observed.damage_share));
        }
        std::cout << "recognition: development damage share frames " << shares.size() << '/' << shares.size() << " passed\n";
    }
    if(has_two_boss) {
        // The opening overlay hides the lower stroke of the hundreds digit.
        const auto covered=analyze_capture(load_arkocr_frame(two_boss_package,978),models);
        if(covered.remaining_time.reason!="unreadable_countdown" || covered.remaining_time.value)
            throw Error("test_failed","A partially covered countdown was accepted");
        for(const auto& [frame_index,seconds] : {std::pair{1029,12},std::pair{1031,8},std::pair{1035,0}}) {
            const auto observed=analyze_capture(load_arkocr_frame(two_boss_package,frame_index),models);
            if(observed.reason!="boss_panorama_view_label" || observed.remaining_time.value!=seconds)
                throw Error("test_failed","The countdown of a boss fight was not read at frame "+std::to_string(frame_index));
        }
        struct LayersSample { std::string name; std::optional<int> layers, with_temporary; bool operator==(const LayersSample&) const = default; };
        const auto layers_at=[&](int frame_index) {
            std::vector<LayersSample> read;
            for(const auto& entry : analyze_capture(load_arkocr_frame(two_boss_package,frame_index),models).covenant_layers)
                read.push_back({entry.name,entry.layers,entry.layers_with_temporary});
            return read;
        };
        // In combat the 乌萨斯 total is orange; in the next rest it is white again. 助力 is the known gray-zero gap.
        const std::vector<LayersSample> combat{{"乌萨斯",{},153},{"突袭",50,{}},{"灵巧",18,{}},{"聚合",0,{}},{"奥术",0,{}},
            {"助力",{},{}},{"绝技",{},{}}};
        if(layers_at(531)!=combat) throw Error("test_failed","Development temporary layers changed at frame 531");
        if(layers_at(874)[0]!=LayersSample{"乌",{},{}}) throw Error("test_failed","A covered orange number was read at frame 874");
        const auto hidden=analyze_capture(load_arkocr_frame(two_boss_package,911),models);
        if(hidden.category!="ordinary_in_game" || hidden.round.reason!="round_hidden_question_marks")
            throw Error("test_failed","The round hidden between the boss fights was not reported: "+hidden.round.reason);
        // Both boss fights, docked to the vertical middle on 1920x1200.
        const std::vector<std::pair<int,std::vector<std::optional<int>>>> shares{{861,{}},{894,{27,20,20}},{1006,{15,12,5}}};
        for(const auto& [frame_index,expected] : shares) {
            const auto observed=analyze_capture(load_arkocr_frame(two_boss_package,frame_index),models);
            std::vector<std::optional<int>> read;
            for(const auto& row : observed.damage_share) read.push_back(row.percent);
            if(read!=expected) throw Error("test_failed","Development damage share frame "+std::to_string(frame_index)+
                " changed: "+damage_share_json(observed.damage_share));
        }
        std::cout << "recognition: development two-boss package temporary layers, hidden round and damage share passed\n";
    }
    std::cout << "recognition: development stage frames "
        << stage_checks-stage_failures << '/' << stage_checks << " passed\n";
    if(stage_failures) throw Error("test_failed","Development stage checks failed");
}

void test_arkocr(const fs::path& root,const fs::path& png) {
    using Microsoft::WRL::ComPtr;
    auto check_hr=[](HRESULT result) { if(FAILED(result)) throw Error("test_failed","WIC synthetic image encoding failed"); };
    const auto initialized=RoInitialize(RO_INIT_MULTITHREADED);
    if(initialized!=RPC_E_CHANGED_MODE) check_hr(initialized);
    struct Apartment { bool owned; ~Apartment(){ if(owned) { winrt::clear_factory_cache(); RoUninitialize(); } } } apartment{SUCCEEDED(initialized)};
    auto write_jpeg=[&](const fs::path& path,int width,int height,const std::array<std::uint8_t,3>& color) {
        ComPtr<IWICImagingFactory> factory;
        check_hr(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
        ComPtr<IWICStream> stream; check_hr(factory->CreateStream(&stream));
        check_hr(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));
        ComPtr<IWICBitmapEncoder> encoder; check_hr(factory->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder));
        check_hr(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
        ComPtr<IWICBitmapFrameEncode> frame; ComPtr<IPropertyBag2> properties;
        check_hr(encoder->CreateNewFrame(&frame,&properties)); check_hr(frame->Initialize(properties.Get()));
        check_hr(frame->SetSize(width,height)); WICPixelFormatGUID pixel_format=GUID_WICPixelFormat24bppBGR;
        check_hr(frame->SetPixelFormat(&pixel_format));
        if(pixel_format!=GUID_WICPixelFormat24bppBGR) throw Error("test_failed","WIC encoder changed synthetic BGR format");
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width)*height*3);
        for(std::size_t i=0;i<pixels.size();i+=3) {
            pixels[i]=color[2]; pixels[i+1]=color[1]; pixels[i+2]=color[0];
        }
        check_hr(frame->WritePixels(height,width*3,static_cast<UINT>(pixels.size()),pixels.data()));
        check_hr(frame->Commit()); check_hr(encoder->Commit());
    };
    auto write_text=[](const fs::path& path,const std::string& value) {
        std::ofstream output(path,std::ios::binary|std::ios::trunc); output<<value;
        if(!output) throw Error("test_failed","Cannot write synthetic arkocr fixture");
    };
    const auto package=root/L"arkocr-20261205T094254Z-10fca733d995";
    fs::create_directories(package/L"frames");
    const std::string package_id="arkocr-20261205T094254Z-10fca733d995";
    const auto manifest=[&](const std::string& schema="arkocr-package/2") {
        return std::string("{\"schema\":\"")+schema+"\",\"package_id\":\""+package_id+
            "\",\"recorder_version\":\"0.2.0\",\"started_at_utc\":\"2026-12-05T09:42:54.256Z\",\"finished_at_utc\":\"2026-12-05T09:54:47.813Z\",\"recovered\":false,\"frame_count\":2,\"capture\":{\"interval_ms\":2000,\"dedupe\":\"exact\",\"format\":\"jpeg_q95_444\",\"region\":\"client\",\"cursor\":false},\"os_version\":\"10.0.26100\",\"game\":{\"exe_name\":\"Arknights.exe\",\"title\":\"Synthetic\",\"class_name\":\"UnityWndClass\"},\"client_sizes\":[{\"width\":64,\"height\":36,\"frames\":2}]}";
    };
    const auto frame_json=[](int index,int width,int height,const char* ticks) {
        return std::string("{\"index\":")+std::to_string(index)+",\"captured_at_utc\":\"2026-12-05T09:42:5"+
            std::to_string(index)+".261Z\",\"source_time_100ns\":\""+ticks+"\",\"client\":{\"width\":"+
            std::to_string(width)+",\"height\":"+std::to_string(height)+"},\"window\":{\"width\":"+
            std::to_string(width)+",\"height\":"+std::to_string(height)+"},\"dpi\":96}";
    };
    const auto manifest_json=manifest();
    const auto first_json=frame_json(1,64,36,"247599596817"), second_json=frame_json(2,64,36,"247599796817");
    write_text(package/L"manifest.json"," \r\n{\r\n"+manifest_json.substr(1)+"\t\r\n");
    write_text(package/L"frames/000001.json","\t{\n"+first_json.substr(1)+"\r ");
    write_text(package/L"frames/000002.json",second_json);
    const std::array<std::uint8_t,3> first_color{180,70,35},second_color{25,150,210};
    write_jpeg(package/L"frames/000001.jpg",64,36,first_color);
    write_jpeg(package/L"frames/000002.jpg",64,36,second_color);
    const auto first=load_arkocr_frame(package,1),second=load_arkocr_frame(package,2);
    auto near_color=[](const Frame& frame,const std::array<std::uint8_t,3>& color) {
        if(frame.width!=64||frame.height!=36||frame.rgb.size()!=64*36*3) return false;
        for(int channel=0;channel<3;++channel)
            if(std::abs(static_cast<int>(frame.rgb[channel])-color[channel])>8) return false;
        return true;
    };
    if(first.id!=package_id+"/000001"||second.id!=package_id+"/000002"||!near_color(first.capture.frame,first_color)||
       !near_color(second.capture.frame,second_color)||first.capture.frame.source_time_100ns!=247599596817LL||
       second.capture.frame.source_time_100ns!=247599796817LL||!first.package_frame||!second.package_frame||
       first.package_frame->package_id!=package_id||second.package_frame->package_id!=package_id||
       first.package_frame->index!=1||second.package_frame->index!=2)
        throw Error("test_failed","Arkocr frames lost identity, RGB, size, or timestamp");
    auto check_metadata=[&](const LoadedCapture& loaded,int index,const std::string& expected_frame) {
        const auto metadata=winrt::Windows::Data::Json::JsonObject::Parse(winrt::hstring(wide(loaded.metadata_json)));
        const auto expected="{\"source_format\":\"arkocr-package/2\",\"frame_index\":"+std::to_string(index)+
            ",\"manifest\":{  "+manifest_json.substr(1)+",\"frame\":"+expected_frame+"}";
        if(loaded.metadata_json!=expected || metadata.GetNamedObject(L"manifest").GetNamedString(L"package_id")!=winrt::to_hstring(package_id) ||
           metadata.GetNamedObject(L"frame").GetNamedNumber(L"index")!=index)
            throw Error("test_failed","Arkocr metadata did not preserve both source JSON files");
    };
    check_metadata(first,1,"{ "+first_json.substr(1));
    check_metadata(second,2,second_json);
    if(first.directory!=fs::absolute(package) || first.capture.method!="arkocr" ||
       first.capture.requested_at!="2026-12-05T09:42:51.261Z" || first.capture.completed_at!=first.capture.requested_at ||
       first.capture.window.width!=64 || first.capture.window.height!=36 || first.capture.window.title!="Synthetic" ||
       first.capture.window.executable!="Arknights.exe" || first.capture.window.class_name!="UnityWndClass")
        throw Error("test_failed","Arkocr frame lost capture or game metadata");
    std::cout << "recognition: synthetic arkocr JPEG frames preserve RGB and provenance passed\n";
    auto arkocr_error=[&](const char* code,auto action) {
        try { action(); } catch(const Error& e) { if(e.code==code) return; throw Error("test_failed",std::string("Expected ")+code+", received "+e.code); }
        throw Error("test_failed",std::string("Expected ")+code);
    };
    arkocr_error("invalid_argument",[&]{load_arkocr_frame(package,0);});
    arkocr_error("invalid_argument",[&]{load_arkocr_frame(package,3);});
    std::cout << "recognition: arkocr frame index bounds passed\n";
    const auto frame_path=package/L"frames/000001.json";
    write_text(frame_path,frame_json(2,64,36,"247599596817"));
    arkocr_error("archive_metadata_invalid",[&]{load_arkocr_frame(package,1);});
    std::cout << "recognition: arkocr frame index mismatch rejection passed\n";
    write_text(frame_path,frame_json(1,63,36,"247599596817"));
    arkocr_error("archive_image_dimensions",[&]{load_arkocr_frame(package,1);});
    write_text(frame_path,frame_json(1,64,36,"247599596817"));
    std::cout << "recognition: arkocr JPEG dimension mismatch rejection passed\n";
    fs::copy_file(png,package/L"frames/000001.jpg",fs::copy_options::overwrite_existing);
    arkocr_error("archive_image_invalid",[&]{load_arkocr_frame(package,1);});
    std::cout << "recognition: arkocr PNG container rejection passed\n";
    fs::remove(package/L"manifest.json");
    arkocr_error("archive_metadata_missing",[&]{load_arkocr_frame(package,1);});
    std::cout << "recognition: arkocr missing manifest rejection passed\n";
    write_text(package/L"manifest.json",manifest("arkocr-package/1"));
    arkocr_error("archive_version",[&]{load_arkocr_frame(package,1);});
    std::cout << "recognition: arkocr unsupported manifest schema rejection passed\n";
    auto unsupported_format=manifest();
    unsupported_format.replace(unsupported_format.find("jpeg_q95_444"),12,"png");
    write_text(package/L"manifest.json",unsupported_format);
    arkocr_error("archive_version",[&]{load_arkocr_frame(package,1);});
    std::cout << "recognition: arkocr unsupported manifest format rejection passed\n";
    OcrModels models({});
    auto arkocr_analysis=analyze_capture(first,models);
    if(arkocr_analysis.reason!="unsupported_dimensions"||arkocr_analysis.source.id!=first.id||
       arkocr_analysis.source.metadata_json!=first.metadata_json||arkocr_analysis.source.capture.frame.rgb!=first.capture.frame.rgb)
        throw Error("test_failed","Unsupported arkocr dimensions lost analysis provenance");
    std::cout << "recognition: undersized arkocr analysis retains provenance passed\n";
    for(const auto [width,height] : {std::pair{1280,720},std::pair{1360,768},std::pair{1280,800},std::pair{1280,960},
                                     std::pair{1024,768},std::pair{1439,1080},std::pair{2560,1080},std::pair{2560,1343}}) {
        auto sized=first; sized.capture.frame={width,height,std::vector<std::uint8_t>(static_cast<size_t>(width)*height*3)};
        if(analyze_capture(sized,models).reason!="unsupported_dimensions") throw Error("test_failed","Unsupported window size was analyzed");
    }
    for(const auto [width,height] : {std::pair{1440,1080},std::pair{1600,900},std::pair{1600,1200},std::pair{1920,1080},
                                     std::pair{2048,1080},std::pair{2558,1343},std::pair{3840,2160}}) {
        auto sized=first; sized.capture.frame={width,height,std::vector<std::uint8_t>(static_cast<size_t>(width)*height*3)};
        // Without an MAA root, passing the size gate surfaces as the model error.
        arkocr_error("recognition_model",[&]{analyze_capture(sized,models);});
    }
    std::cout << "recognition: window sizes below UI scale 0.75 or outside 4:3-2558x1343 rejected passed\n";
    const auto output=root/L"arkocr-states";
    const auto state=load_state_record(save_state_record(arkocr_analysis,output));
    const auto& source=std::get<PackageFrameSource>(state.source);
    if(source.package_id!=package_id||source.frame_index!=1||source.captured_at!=first.capture.requested_at||
       source.source_time_100ns!=first.capture.frame.source_time_100ns||source.package_directory!=fs::absolute(package)||
       state.source_metadata_json!=first.metadata_json)
        throw Error("test_failed","Package state lost frame linkage or metadata");
    const auto original=state_record_json(state);
    const auto corrupt=output/L"corrupt.json";
    auto bad_package_state=[&](const std::string& from,const std::string& to,const char* code="state_invalid") {
        auto content=original;
        const auto pos=content.find(from);
        if(pos==std::string::npos) throw Error("test_failed","Package state corruption fixture missing");
        content.replace(pos,from.size(),to);
        write_text(corrupt,content);
        arkocr_error(code,[&]{load_state_record(corrupt);});
    };
    bad_package_state("\"frame_index\":1","\"frame_index\":2");
    bad_package_state(package_id,"arkocr-20261205T094254Z-aaaaaaaaaaaa");
    bad_package_state(source.captured_at,"2026-12-05T09:42:50.261Z");
    bad_package_state("\"source_time_100ns\":\"247599596817\"","\"source_time_100ns\":\"247599596818\"");
    bad_package_state("\"kind\":\"package_frame\"","\"kind\":\"unknown\"");
    bad_package_state("\"schema_version\":3","\"schema_version\":2","state_version");
    bad_package_state("\"source_format\\\":\\\"arkocr-package/2","\"source_format\\\":\\\"arkocr-package/3");
    std::cout << "state: arkocr package frame roundtrip, linkage, kind, and version passed\n";
    const std::string gaps="{\"duplicate\":3,\"no_new_frame\":1,\"window_unavailable\":0,\"window_changed\":0,\"stream_restarts\":0}";
    auto v3_frame_json=second_json;
    v3_frame_json.insert(v3_frame_json.size()-1,",\"since_previous\":"+gaps);
    write_text(package/L"frames/000002.json",v3_frame_json);
    struct V3Case { const char* name; bool recovered; std::string player_settings,after_last_frame; };
    const std::array<V3Case,2> v3_cases{{
        {"finished",false,R"({"ui_scale":100,"hud_skin":"default","confirmed_at_utc":"2026-12-05T09:42:54.255Z"})",gaps},
        {"recovered_null_settings",true,"null","null"}}};
    for(const auto& [name,recovered,settings,after_last_frame]:v3_cases) {
        auto v3_manifest=manifest("arkocr-package/3");
        v3_manifest.replace(v3_manifest.find("0.2.0"),5,"0.3.1");
        if(recovered) v3_manifest.replace(v3_manifest.find("\"recovered\":false"),17,"\"recovered\":true");
        v3_manifest.insert(v3_manifest.size()-1,",\"player_settings\":"+settings+",\"gap_totals\":"+gaps+",\"after_last_frame\":"+after_last_frame);
        write_text(package/L"manifest.json",v3_manifest);
        const auto v3=load_arkocr_frame(package,2);
        if(v3.id!=package_id+"/000002"||!near_color(v3.capture.frame,second_color)||
           v3.metadata_json!="{\"source_format\":\"arkocr-package/3\",\"frame_index\":2,\"manifest\":"+v3_manifest+",\"frame\":"+v3_frame_json+"}")
            throw Error("test_failed",std::string("Arkocr schema 3 frame lost identity, RGB, or source JSON: ")+name);
        const auto v3_state=load_state_record(save_state_record(analyze_capture(v3,models),root/L"arkocr-v3-states"/name));
        if(v3_state.source_metadata_json!=v3.metadata_json)
            throw Error("test_failed",std::string("Arkocr schema 3 state lost source metadata: ")+name);
    }
    std::cout << "recognition/state: arkocr-package/3 frame load and state roundtrip for finished and recovered (null player settings) manifests passed\n";
}
}
void run_screen_rules_tests();
void run_covenant_bar_tests();
void run_press_recheck_package_tests();
void run_damage_share_tests();
int run_recognition_tests() {
    try {
        test_parallel_reads();
        test_development_fields();
        run_screen_rules_tests();
        run_covenant_bar_tests();
        run_press_recheck_package_tests();
        run_damage_share_tests();
        {
            Frame source; source.width=1920; source.height=1200;
            source.rgb.resize(static_cast<std::size_t>(source.width)*source.height*3);
            for(std::size_t i=0;i<static_cast<std::size_t>(source.width)*source.height;++i) {
                source.rgb[i*3]=static_cast<std::uint8_t>(i);
                source.rgb[i*3+1]=static_cast<std::uint8_t>(i>>8);
                source.rgb[i*3+2]=static_cast<std::uint8_t>(i>>16);
            }
            const ReferenceView view(source);
            for(const auto anchor : {Anchor::Left,Anchor::Center,Anchor::Right})
            for(const auto dock : {Dock::Top,Dock::Middle,Dock::Bottom}) {
                const auto crop=view.crop({anchor,dock,123,456,37,29});
                if(crop.width!=37 || crop.height!=29 || crop.rgb.size()!=37*29*3)
                    throw Error("test_failed","ReferenceView changed the requested crop shape");
                for(int y=0;y<crop.height;++y) for(int x=0;x<crop.width*3;++x)
                    if(crop.rgb[static_cast<std::size_t>(y)*crop.width*3+x] != source.rgb[(static_cast<std::size_t>(y+456)*source.width+123)*3+x])
                        throw Error("test_failed","ReferenceView changed a 1920x1200 source pixel");
            }
            std::cout << "recognition: ReferenceView exact pixels for all anchors passed\n";
        }
        {
            // 2558x1343 is height-bound: scale 1343/1080, 137 spare columns and -120 spare rows.
            Frame source; source.width=2558; source.height=1343;
            source.rgb.resize(static_cast<std::size_t>(source.width)*source.height*3);
            const std::array<Region,3> regions{{
                {Anchor::Right,Dock::Top,1748,125,50,53}, {Anchor::Left,Dock::Bottom,100,1025,50,53}, {Anchor::Center,Dock::Middle,900,700,50,53}
            }};
            const std::array<std::array<std::uint8_t,3>,3> colors{{{220,30,40},{20,210,50},{30,60,230}}};
            const double scale=1343/1080.0, spare_x=2558/scale-1920, spare_y=1343/scale-1200;
            const std::array<double,3> offsets_x{{spare_x,0.0,spare_x/2}}, offsets_y{{0.0,spare_y,spare_y/2}};
            for(std::size_t i=0;i<regions.size();++i) {
                const auto& region=regions[i];
                const int left=static_cast<int>((region.x+offsets_x[i])*scale)+1;
                const int right=static_cast<int>((region.x+offsets_x[i]+region.width)*scale)-1;
                const int top=static_cast<int>((region.y+offsets_y[i])*scale)+1;
                const int bottom=static_cast<int>((region.y+offsets_y[i]+region.height)*scale)-1;
                for(int y=top;y<bottom;++y) for(int x=left;x<right;++x)
                    std::copy(colors[i].begin(),colors[i].end(),source.rgb.begin()+(static_cast<std::size_t>(y)*source.width+x)*3);
            }
            const ReferenceView view(source);
            for(std::size_t i=0;i<regions.size();++i) {
                const auto region=regions[i]; const auto crop=view.crop(region);
                if(crop.width!=region.width || crop.height!=region.height ||
                   crop.rgb.size()!=static_cast<std::size_t>(region.width)*region.height*3)
                    throw Error("test_failed","ReferenceView changed the requested scaled crop shape");
                for(int y=2;y<crop.height-2;++y) for(int x=2;x<crop.width-2;++x)
                    for(int channel=0;channel<3;++channel)
                        if(crop.rgb[(static_cast<std::size_t>(y)*crop.width+x)*3+channel]!=colors[i][channel])
                            throw Error("test_failed","ReferenceView missed a scaled anchored solid region");
                for(const auto anchor : {Anchor::Left,Anchor::Center,Anchor::Right})
                for(const auto dock : {Dock::Top,Dock::Middle,Dock::Bottom}) if(anchor!=region.anchor || dock!=region.dock) {
                    const auto wrong_crop=view.crop({anchor,dock,region.x,region.y,region.width,region.height});
                    if(wrong_crop.width!=crop.width || wrong_crop.height!=crop.height || wrong_crop.rgb.size()!=crop.rgb.size())
                        throw Error("test_failed","ReferenceView changed crop shape with anchor");
                    for(auto value:wrong_crop.rgb) if(value) throw Error("test_failed","Anchored region appeared at the wrong anchor or dock");
                }
            }
            std::cout << "recognition: ReferenceView scaled horizontal anchors and vertical docks passed\n";
        }
        {
            // 2560x1440 has scale 4/3: reference pixel (0,0) covers 1/16 of source pixel (1,1).
            Frame source; source.width=2560; source.height=1440;
            source.rgb.resize(static_cast<std::size_t>(source.width)*source.height*3);
            const auto corner_pixel=(static_cast<std::size_t>(source.width)+1)*3;
            source.rgb[corner_pixel]=180;
            source.rgb[corner_pixel+1]=90;
            source.rgb[corner_pixel+2]=45;
            const auto fractional=ReferenceView(source).crop({Anchor::Left,Dock::Top,0,0,1,1});
            if(fractional.width!=1 || fractional.height!=1 || fractional.rgb!=std::vector<std::uint8_t>{11,6,3})
                throw Error("test_failed","ReferenceView fractional coverage or rounding changed");
            std::cout << "recognition: ReferenceView fractional area weighting passed\n";
        }
        {
            Frame source; source.width=1920; source.height=1200;
            source.rgb.resize(static_cast<std::size_t>(source.width)*source.height*3);
            bool rejected=false;
            try { ReferenceView(source).crop({Anchor::Left,Dock::Top,1919,1199,2,2}); }
            catch(const Error& e) {
                if(e.code!="recognition_input") throw Error("test_failed",std::string("Expected recognition_input, received ")+e.code);
                rejected=true;
            }
            if(!rejected) throw Error("test_failed","ReferenceView accepted an out-of-frame footprint");
            std::cout << "recognition: ReferenceView rejects out-of-frame footprints passed\n";
        }
        const auto root = fs::temp_directory_path() / wide("recognition-" + unique_id());
        struct Cleanup { fs::path p; ~Cleanup(){ std::error_code ec; fs::remove_all(p, ec); } } cleanup{root};
        Capture c;
        c.window.hwnd = 123; c.window.pid = 456; c.window.process_created = 133000000000000001;
        c.window.width = 2; c.window.height = 1; c.window.title = "合成截图";
        c.window.visible = true; c.method = "wgc";
        c.requested_at = "2026-11-15T00:00:00.000Z"; c.completed_at = c.requested_at;
        c.frame = {2, 1, {255,0,0,0,128,255}};
        c.frame.source_time_100ns = 1;
        const auto saved = save_capture(c, root);
        const auto loaded = load_capture_archive(saved.directory);
        if (loaded.id != saved.id || loaded.package_frame || loaded.capture.frame.rgb != c.frame.rgb ||
            loaded.capture.window.process_created != c.window.process_created || loaded.capture.window.title != c.window.title ||
            loaded.capture.frame.width != 2 || loaded.capture.frame.height != 1 || loaded.capture.frame.source_time_100ns != 1)
            throw Error("test_failed", "Archive did not preserve RGB pixels and source association");
        std::cout << "recognition: RGB archive and provenance passed\n";
        test_arkocr(root,saved.directory / L"raw.png");
        OcrModels empty_models({});
        auto observation = analyze_capture_archive(saved.directory, empty_models);
        if(observation.category != "unknown" || observation.source.id != saved.id ||
           observation.source.capture.frame.rgb != c.frame.rgb || observation.reason != "unsupported_dimensions")
            throw Error("test_failed", "Unsupported image analysis lost unknown or source association");
        std::cout << "recognition: unsupported screen is unknown with provenance passed\n";
        auto synthetic = observation;
        synthetic.category="ordinary_in_game"; synthetic.reason="synthetic_fixture";
        synthetic.runtime_version="synthetic-runtime";
        synthetic.model_sha256=std::string(64,'e'); synthetic.dictionary_sha256=std::string(64,'f');
        synthetic.funds.status="recognized"; synthetic.funds.value=4;
        synthetic.funds.confidence=.99; synthetic.funds.reason="synthetic_fixture"; synthetic.funds.raw_text="4";
        synthetic.funds.model_sha256=std::string(64,'a'); synthetic.funds.dictionary_sha256=std::string(64,'b');
        synthetic.round={"recognized",12,.98,"synthetic_fixture","12",std::string(64,'1'),std::string(64,'2')};
        synthetic.stage={"recognized","combat",.99,"synthetic_fixture","0/3",std::string(64,'a'),std::string(64,'b')};
        synthetic.remaining_time={"recognized",47,.99,"synthetic_fixture","47",std::string(64,'c'),std::string(64,'d')};
        synthetic.covenant_bar=classify_covenant_bar({{570.0710823,690.1,810.05,930.6,1049.95,1169.9,1289.9},false,true});
        for(const double center : synthetic.covenant_bar.rings.full_centers)
            synthetic.covenant_layers.push_back({center,"盟约",.9871234567,{},{},"",0,CovenantLayersReason::NoCount});
        synthetic.covenant_layers[1]={690.1,"奥术",.99,264,{},"264",.98,CovenantLayersReason::CountDigits};
        synthetic.covenant_layers[2]={810.05,"乌萨斯",.99,{},175,"175",.97,CovenantLayersReason::TemporaryDigits};
        synthetic.damage_share={{18,"18",.99,DamageShareReason::PercentDigits},{{},"o",.989,DamageShareReason::UnreadablePercent}};
        const auto record_file=save_state_record(synthetic,root / L"states");
        const auto state=load_state_record(record_file);
        const auto& state_source=std::get<WgcRecordSource>(state.source);
        if(state.observation_status!="historical" || state.funds.value!=4 || state.funds.status!="recognized" ||
           state_source.frame_id!=saved.id || state.source_metadata_json!=loaded.metadata_json ||
           state_source.request_start!=c.requested_at || state_source.request_end!=c.completed_at ||
           state_source.directory!=fs::absolute(saved.directory) || state.funds.model_sha256!=std::string(64,'a'))
            throw Error("test_failed","Saved state lost historical value/source/provenance");
        if(state.stage.value!="combat" || state.remaining_time.value!=47 || state.remaining_time.model_sha256!=std::string(64,'c'))
            throw Error("test_failed","State lost independent stage/time provenance");
        if(state.round.status!="recognized" || state.round.value!=12 || state.round.confidence!=synthetic.round.confidence ||
           state.round.reason!=synthetic.round.reason || state.round.raw_text!=synthetic.round.raw_text ||
           state.round.model_sha256!=synthetic.round.model_sha256 || state.round.dictionary_sha256!=synthetic.round.dictionary_sha256)
            throw Error("test_failed","State lost recognized round or its provenance");
        if(state.covenant_bar.rings.full_centers!=synthetic.covenant_bar.rings.full_centers ||
           state.covenant_bar.rings.partial_left || !state.covenant_bar.rings.partial_right ||
           state.covenant_bar.lattice_x!=synthetic.covenant_bar.lattice_x ||
           state.covenant_bar.alignment!=CovenantBarAlignment::LeftAligned ||
           state.covenant_bar.reason!=CovenantBarReason::Recognized)
            throw Error("test_failed","State lost the covenant bar observation");
        if(state.covenant_layers!=synthetic.covenant_layers) throw Error("test_failed","State lost the covenant layers");
        if(state.damage_share!=synthetic.damage_share) throw Error("test_failed","State lost the damage share");
        std::cout << "state: covenant bar rings, lattice, alignment and reason round-trip exactly passed\n";
        std::cout << "state: recognized value reloads as historical with source passed\n";
        const auto unknown_file=save_state_record(observation,root / L"states");
        const auto unknown_state=load_state_record(unknown_file);
        if(unknown_file==record_file || unknown_state.funds.value ||
           unknown_state.funds.status!="unknown" || load_state_record(record_file).funds.value!=4)
            throw Error("test_failed","Unknown snapshot overwrote history or became zero/known");
        if(unknown_state.round.status!="unknown" || unknown_state.round.value ||
           state_record_json(unknown_state).find("\"round\":{\"status\":\"unknown\",\"value\":null")==std::string::npos)
            throw Error("test_failed","Unknown round did not round-trip as null");
        fs::rename(saved.directory,saved.directory.wstring()+L"-moved");
        if(load_state_record(record_file).source_metadata_json!=loaded.metadata_json)
            throw Error("test_failed","Reload incorrectly depends on original archive presence");
        fs::rename(saved.directory.wstring()+L"-moved",saved.directory);
        auto state_error=[&](const char* code,auto action) {
            try {action();} catch(const Error& e) {if(e.code==code)return;throw Error("test_failed",std::string("Expected ")+code+", got "+e.code);}
            throw Error("test_failed",std::string("Expected ")+code);
        };
        std::ifstream state_input(record_file,std::ios::binary);
        const std::string original_state((std::istreambuf_iterator<char>(state_input)),{});state_input.close();
        auto corrupt=root/L"corrupt-state.json";
        auto bad_state=[&](const std::string& from,const std::string& to,const char* code) {
            auto content=original_state;auto pos=content.find(from);if(pos==std::string::npos)throw Error("test_failed","State corruption fixture missing");
            content.replace(pos,from.size(),to);std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<content;out.close();
            state_error(code,[&]{load_state_record(corrupt);});
        };
        for(const auto& category : {"ordinary_in_game", "out_of_game", "special_in_game"}) {
            auto classified=observation;
            classified.category=category; classified.special_view=classified.category=="special_in_game"?"covenant_overlay":"";
            classified.model_sha256=std::string(64,'e'); classified.dictionary_sha256=std::string(64,'f');
            classified.runtime_version="synthetic-runtime";
            const auto complete_file=save_state_record(classified,root/L"classifier-provenance");
            std::ifstream input(complete_file,std::ios::binary);
            const std::string complete((std::istreambuf_iterator<char>(input)),{}); input.close();
            for(auto field : {&Analysis::model_sha256, &Analysis::dictionary_sha256, &Analysis::runtime_version}) {
                auto incomplete=classified; const auto present=incomplete.*field; (incomplete.*field).clear();
                state_error("state_invalid",[&]{save_state_record(incomplete,root/L"invalid-classifier-output");});
                auto content=complete; const auto at=content.find(present);
                if(at==std::string::npos) throw Error("test_failed","Missing classifier corruption fixture");
                content.erase(at,present.size());
                {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<content;}
                state_error("state_invalid",[&]{load_state_record(corrupt);});
            }
        }
        for(const auto* view : {"covenant_overlay","role_skill_overlay"}) {
            auto special=observation;
            special.category="special_in_game";
            special.special_view=view;
            special.model_sha256=std::string(64,'e');
            special.dictionary_sha256=std::string(64,'f');
            special.runtime_version="synthetic-runtime";
            const auto historical=load_state_record(save_state_record(special,root/L"special-history"));
            if(historical.special_view!=view || historical.category!="special_in_game" ||
               historical.observation_status!="historical")
                throw Error("test_failed","Special state did not round-trip as historical");
            if(special.special_view=="covenant_overlay") {
                const auto valid_special=state_record_json(historical);
                for(const auto* legacy_view : {"result","information"}) {
                    auto content=valid_special;
                    content.replace(content.find(special.special_view),special.special_view.size(),legacy_view);
                    {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<content;}
                    state_error("state_invalid",[&]{load_state_record(corrupt);});
                }
            }
        }
        if(fs::exists(root/L"invalid-classifier-output")) throw Error("test_failed","Incomplete classifier state was published");
        const auto unsupported=load_state_record(unknown_file);
        if(!unsupported.model_sha256.empty() || !unsupported.dictionary_sha256.empty() || !unsupported.runtime_version.empty())
            throw Error("test_failed","Unsupported-dimensions fixture unexpectedly has classifier provenance");
        std::cout << "state: classifier provenance validation passed\n";
        bad_state("\"schema_version\":3","\"schema_version\":1","state_version");
        bad_state("\"schema_version\":3","\"schema_version\":99","state_version");
        bad_state("\"round\":","\"missing_round\":","state_invalid");
        for(const auto* value : {"0","100","1.5","null"})
            bad_state("\"value\":12",std::string("\"value\":")+value,"state_invalid");
        bad_state("\"stage\":","\"missing_stage\":","state_invalid");
        bad_state("\"alignment\":\"left_aligned\"","\"alignment\":\"sideways\"","state_invalid");
        bad_state("\"alignment\":\"left_aligned\"","\"alignment\":null","state_invalid");
        bad_state("\"alignment\":\"left_aligned\"","\"alignment\":\"right_aligned\"","state_invalid");
        bad_state("\"reason\":\"recognized\"","\"reason\":\"unaligned_end\"","state_invalid");
        bad_state("\"reason\":\"recognized\"","\"reason\":\"no_rings\"","state_invalid");
        bad_state("\"reason\":\"recognized\"","\"reason\":\"guessed\"","state_invalid");
        const auto lattice_begin=original_state.find("\"lattice_x\":");
        if(lattice_begin==std::string::npos) throw Error("test_failed","Covenant lattice corruption fixture missing");
        const auto lattice_end=original_state.find(',',lattice_begin);
        const auto lattice_field=original_state.substr(lattice_begin,lattice_end-lattice_begin);
        bad_state(lattice_field,"\"lattice_x\":null","state_invalid");
        bad_state(lattice_field,"\"lattice_x\":571","state_invalid");
        bad_state("\"full_centers\":[570.0710823","\"full_centers\":[700","state_invalid");
        bad_state("\"partial_right\":true","\"partial_right\":1","state_invalid");
        bad_state("\"rings\":","\"missing_rings\":","state_invalid");
        {
            auto content=original_state;
            const auto begin=content.find(",\"covenant_bar\":"), end=content.find(",\"evidence\":");
            if(begin==std::string::npos || end<begin) throw Error("test_failed","Covenant bar fixture missing");
            content.erase(begin,end-begin);
            {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<content;}
            const auto legacy=load_state_record(corrupt);
            if(legacy.covenant_bar.reason!=CovenantBarReason::ScreenNotSupported || legacy.covenant_bar.alignment ||
               !legacy.covenant_bar.rings.full_centers.empty() || !legacy.covenant_layers.empty())
                throw Error("test_failed","Record without covenant bar did not load as not detected");
            auto outside=observation;
            outside.covenant_bar.reason=CovenantBarReason::NoRings;
            state_error("state_invalid",[&]{save_state_record(outside,root/L"invalid-covenant-output");});
            outside.covenant_bar.reason=CovenantBarReason::UnsupportedLayout;
            state_error("state_invalid",[&]{save_state_record(outside,root/L"invalid-covenant-output");});
            const auto no_detection=covenant_bar_json(unsupported.covenant_bar);
            content=state_record_json(unsupported);
            const auto at=content.find(no_detection);
            if(at==std::string::npos) throw Error("test_failed","Unsupported-layout corruption fixture missing");
            content.replace(at,no_detection.size(),covenant_bar_json(outside.covenant_bar));
            {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<content;}
            state_error("state_invalid",[&]{load_state_record(corrupt);});
            if(fs::exists(root/L"invalid-covenant-output")) throw Error("test_failed","Invalid covenant state was published");
        }
        bad_state("\"layers\":264","\"layers\":null","state_invalid");
        bad_state("\"layers\":264","\"layers\":-1","state_invalid");
        bad_state("\"layers\":264","\"layers\":0","state_invalid");
        bad_state("\"layers\":264,\"count_text\":\"264\"","\"layers\":1000,\"count_text\":\"1000\"","state_invalid");
        bad_state("\"reason\":\"count_digits\"","\"reason\":\"no_count\"","state_invalid");
        bad_state("\"reason\":\"count_digits\"","\"reason\":\"unsupported\"","state_invalid");
        bad_state("\"covenant_layers\":[{\"center\":570.0710823","\"covenant_layers\":[{\"center\":571","state_invalid");
        bad_state("\"name_confidence\":0.99,","\"name_confidence\":1.5,","state_invalid");
        bad_state("\"layers\":null,\"layers_with_temporary\":175","\"layers\":175,\"layers_with_temporary\":175","state_invalid");
        bad_state("\"layers\":null,\"layers_with_temporary\":175","\"layers\":null","state_invalid");
        bad_state("\"layers_with_temporary\":175","\"layers_with_temporary\":176","state_invalid");
        bad_state("\"layers\":264,","\"layers\":264,\"layers_with_temporary\":264,","state_invalid");
        bad_state("\"reason\":\"temporary_digits\"","\"reason\":\"temporary_count_not_supported\"","state_invalid");
        {
            // Records of recognizer v12 to v16 have the bar without layers.
            auto content=original_state;
            const auto begin=content.find(",\"covenant_layers\":"), end=content.find(",\"evidence\":");
            if(begin==std::string::npos || end<begin) throw Error("test_failed","Covenant layers fixture missing");
            auto emptied=content;
            emptied.replace(begin,end-begin,",\"covenant_layers\":[]");
            {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<emptied;}
            state_error("state_invalid",[&]{load_state_record(corrupt);});
            content.erase(begin,end-begin);
            {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<content;}
            const auto legacy=load_state_record(corrupt);
            if(!legacy.covenant_layers.empty() || legacy.covenant_bar.rings.full_centers.size()!=7)
                throw Error("test_failed","Record without covenant layers did not keep its bar");
            const auto written=state_record_json(legacy);
            if(written.find("\"covenant_layers\"")!=std::string::npos)
                throw Error("test_failed","Record without covenant layers gained the field");
            auto unread=synthetic;
            unread.covenant_layers.clear();
            state_error("state_invalid",[&]{save_state_record(unread,root/L"missing-layers-output");});
        }
        std::cout << "state: covenant bar validation, unknown-name rejection and pre-v12 records passed\n";
        bad_state("\"percent\":18","\"percent\":19","state_invalid");
        bad_state("\"percent\":18","\"percent\":null","state_invalid");
        bad_state("\"reason\":\"percent_digits\"","\"reason\":\"unsupported\"","state_invalid");
        {
            // A record without rows leaves the key out, so an empty array is not canonical.
            auto content=original_state;
            const auto begin=content.find(",\"damage_share\":"), end=content.find(",\"evidence\":");
            if(begin==std::string::npos || end<begin) throw Error("test_failed","Damage share fixture missing");
            content.replace(begin,end-begin,",\"damage_share\":[]");
            {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<content;}
            state_error("state_invalid",[&]{load_state_record(corrupt);});
            if(state_record_json(unknown_state).find("\"damage_share\"")!=std::string::npos)
                throw Error("test_failed","Record without damage share gained the field");
        }
        std::cout << "state: damage share round-trip and validation passed\n";
        bad_state("\"remaining_time\":","\"missing_remaining_time\":","state_invalid");
        bad_state("\"remaining_time_unit\":\"seconds\"","\"remaining_time_unit\":\"minutes\"","state_invalid");
        bad_state("\"value\":47","\"value\":null","state_invalid");
        bad_state("\"value\":\"combat\"","\"value\":\"unsupported\"","state_invalid");
        bad_state("\"value\":4","\"value\":null","state_invalid");
        bad_state("source_frame","missing_source_frame","state_invalid");
        bad_state("process_created","missing_process_created","state_invalid");
        bad_state("\"status\":\"recognized\"","\"status\":\"unknown\"","state_invalid");
        bad_state("\"observation_status\":\"historical\"","\"observation_status\":\"current\"","state_invalid");
        bad_state("\"confidence\":0.990000","\"confidence\":1.1","state_invalid");
        bad_state("\"frame_id\":","\"missing_frame_id\":","state_invalid");
        bad_state("2026-11-15T00:00:00.000Z","2026-02-30T00:00:00.000Z","state_invalid");
        {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<"{";}
        state_error("state_invalid",[&]{load_state_record(corrupt);});
        {std::ofstream out(corrupt,std::ios::binary|std::ios::trunc);out<<std::string(2*1024*1024+1,' ');}
        state_error("state_resource_limit",[&]{load_state_record(corrupt);});
        state_error("state_missing",[&]{load_state_record(root/L"absent-state.json");});
        auto inconsistent=synthetic;inconsistent.funds.status="unknown";
        state_error("state_invalid",[&]{save_state_record(inconsistent,root/L"invalid-state-output");});
        auto outside_ordinary=observation;
        outside_ordinary.category="out_of_game";
        outside_ordinary.runtime_version=synthetic.runtime_version;
        outside_ordinary.model_sha256=synthetic.model_sha256;
        outside_ordinary.dictionary_sha256=synthetic.dictionary_sha256;
        outside_ordinary.round=synthetic.round;
        state_error("state_invalid",[&]{save_state_record(outside_ordinary,root/L"invalid-state-output");});
        if(fs::exists(root/L"invalid-state-output"))throw Error("test_failed","Invalid state was published");
        if(load_state_record(record_file).funds.value!=4 || load_capture_archive(saved.directory).capture.frame.rgb!=c.frame.rgb)
            throw Error("test_failed","Snapshots changed previous state or raw archive");
        std::cout << "state: unknown/null immutable history, moved archive and corrupt/missing/version/resource rejection passed\n";
        std::cout << "state: recognized and unknown round roundtrip, range, and category validation passed\n";
        // Optional real-development fixture: paths supplied explicitly, never a heldout manifest.
        wchar_t sample[32768]{}, maa[32768]{};
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_DECOUPLING",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            const auto original=load_capture_archive(sample).capture;
            auto erase=[](Capture& capture,int left,int top,int right,int bottom,std::uint8_t value=0) {
                for(int y=top;y<bottom;++y) for(int x=left;x<right;++x) for(int c=0;c<3;++c)
                    capture.frame.rgb[(y*1920+x)*3+c]=value;
            };
            auto unreadable=original;
            erase(unreadable,790,170,1140,205); // All covenant names, not a replacement legal name.
            erase(unreadable,970,27,1041,67); // Enemy progress is deliberately unreadable.
            erase(unreadable,1695,50,1835,160); // Timer fails independently.
            const auto archive=save_capture(unreadable,root);
            OcrModels models(maa);
            const auto observed=analyze_capture_archive(archive.directory,models);
            if(observed.category!="ordinary_in_game" || observed.stage.status!="unknown" || observed.stage.value ||
               observed.remaining_time.status!="unknown" || observed.remaining_time.value || observed.funds.value ||
               observed.source.id!=archive.id || observed.source.capture.frame.rgb!=unreadable.frame.rgb)
                throw Error("test_failed","Reviewed stable layout lost classification/source or invented fields when content was unreadable");
            std::cout << "recognition: reviewed stable structure survives unreadable covenant/progress/timer with independent unknown fields passed\n";
            auto reject=[&](Capture capture,const char* description) {
                const auto saved_variant=save_capture(capture,root);
                const auto rejected=analyze_capture_archive(saved_variant.directory,models);
                if(rejected.category!="unknown" || rejected.stage.value || rejected.remaining_time.value || rejected.funds.value ||
                   rejected.source.id!=saved_variant.id)
                    throw Error("test_failed",std::string("Inappropriate reviewed layout accepted: ")+description);
            };
            auto hud_only=unreadable;
            erase(hud_only,300,220,1660,850);
            reject(hud_only,"surviving controls with black playfield");
            erase(hud_only,300,220,1660,850,128);
            reject(hud_only,"surviving controls with flat playfield");
            auto missing_control=unreadable;
            erase(missing_control,1690,860,1920,995);
            reject(missing_control,"occluded view control");
            auto missing_structure=unreadable;
            erase(missing_structure,30,20,140,125);
            reject(missing_structure,"occluded return control");
            std::cout << "recognition: reviewed controls over black/flat playfield and occluded key controls rejected\n";
            wchar_t overlay_path[32768]{};
            if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_DECOUPLING_OVERLAY",overlay_path,32768)) {
                const auto overlay=load_capture_archive(overlay_path).capture;
                if(overlay.frame.width!=1920 || overlay.frame.height!=1200)
                    throw Error("test_failed","Reviewed overlay requires supported dimensions");
                auto composite=unreadable;
                for(int y=220;y<805;++y) for(int x=370;x<1555;++x) for(int channel=0;channel<3;++channel)
                    composite.frame.rgb[(y*1920+x)*3+channel]=overlay.frame.rgb[(y*1920+x)*3+channel];
                reject(composite,"reviewed tooltip over otherwise sufficient controls");
                std::cout << "recognition: reviewed tooltip veto survives unreadable covenant/progress/timer passed\n";
            }
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_LOADING_OVER_DIFFICULTY",sample,32768)) {
            wchar_t difficulty[32768]{};
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768) ||
               !GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_DIFFICULTY",difficulty,32768))
                throw Error("test_failed","Loading overlay fixture requires reviewed difficulty and model paths");
            OcrModels models(maa);
            const auto loading=load_capture_archive(sample);
            auto overlaid=load_capture_archive(difficulty).capture;
            if(loading.capture.frame.width!=1920 || loading.capture.frame.height!=1200 ||
               overlaid.frame.width!=1920 || overlaid.frame.height!=1200)
                throw Error("test_failed","Loading overlay fixtures require supported dimensions");
            // Synthetic regression: preserve menu anchors while adding the reviewed feedback band.
            for(int y=1088;y<1170;++y) for(int x=1080;x<1450;++x) for(int channel=0;channel<3;++channel)
                overlaid.frame.rgb[(y*1920+x)*3+channel]=loading.capture.frame.rgb[(y*1920+x)*3+channel];
            const auto archive=save_capture(overlaid,root);
            const auto rejected=analyze_capture_archive(archive.directory,models);
            if(rejected.category!="unknown" || rejected.source.id!=archive.id || rejected.funds.value || rejected.stage.value || rejected.remaining_time.value)
                throw Error("test_failed","Loading feedback over difficulty was accepted as a known screen");
            std::cout << "recognition: synthetic reviewed loading feedback over difficulty rejected\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_CLASSIFICATION",sample,32768)) {
            wchar_t expected[64]{};
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768) ||
               !GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_EXPECTED_CATEGORY",expected,64))
                throw Error("test_failed","Classification fixture requires explicit model root and expected category");
            OcrModels models(maa);
            const auto classified=analyze_capture_archive(sample,models);
            if(classified.category!=utf8(expected) || classified.source.id.empty() ||
               classified.source.directory!=fs::absolute(sample))
                throw Error("test_failed","Development classification/source contract failed: "+classified.category);
            if(classified.category!="ordinary_in_game" && (classified.funds.value || classified.stage.value || classified.remaining_time.value))
                throw Error("test_failed","Rejected/special view confirmed ordinary fields");
            std::cout << "recognition: explicit development classification/source contract passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_DIFFICULTY",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed", "Development fixture requires STRONGHOLD_MAA_ROOT");
            OcrModels models(maa);
            auto classified = analyze_capture_archive(fs::path(sample), models);
            if(classified.category != "out_of_game" || classified.model_sha256.empty() ||
               classified.source.id.empty())
                throw Error("test_failed", "Development difficulty screen was not locally recognized with source/model provenance");
            std::cout << "recognition: development difficulty classification with neural provenance passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_REST",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto classified=analyze_capture_archive(sample,models);
            if(classified.category!="ordinary_in_game") throw Error("test_failed","Stable development rest was not recognized");
            std::cout << "recognition: stable development rest passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_COMBAT",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto classified=analyze_capture_archive(sample,models);
            if(classified.category!="ordinary_in_game" || classified.funds.status!="unknown" || classified.funds.value) throw Error("test_failed","Combat cost was confused with funds or combat not recognized");
            std::cout << "recognition: stable development combat passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_SPECIAL",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            wchar_t previous_path[32768]{};
            fs::path previous_file;
            std::string previous_frame;
            if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_FUNDS_FOUR",previous_path,32768)) {
                const auto previous=analyze_capture_archive(previous_path,models);
                if(previous.funds.value!=4) throw Error("test_failed","Previous development funds4 fixture unreadable");
                previous_frame=previous.source.id;
                previous_file=save_state_record(previous,root/L"special-history");
            }
            const auto special=analyze_capture_archive(sample,models);
            if(special.category!="special_in_game" || special.funds.status!="unknown" || special.funds.value || special.stage.status!="unknown" || special.stage.value || special.remaining_time.status!="unknown" || special.remaining_time.value || special.source.id.empty())
                throw Error("test_failed","Supported development special view was not recognized with unknown ordinary fields and own source");
            if(special.special_view!="covenant_overlay" &&
               special.special_view!="role_skill_overlay")
                throw Error("test_failed","Special subtype missing");
            const auto special_file=save_state_record(special,root/L"special-history");
            const auto historical=load_state_record(special_file);
            const auto& historical_frame=std::get<WgcRecordSource>(historical.source).frame_id;
            const auto original=load_state_record(record_file);
            if(historical.category!="special_in_game" || historical.special_view!=special.special_view ||
               historical_frame!=special.source.id || historical.funds.value || historical.stage.value || historical.stage.status!="unknown" || historical.remaining_time.value || historical.remaining_time.status!="unknown" || historical.observation_status!="historical" ||
               original.funds.value!=4 || std::get<WgcRecordSource>(original.source).frame_id!=saved.id)
                throw Error("test_failed","Special historical snapshot lost subtype/source or confirmed ordinary fields");
            if(!previous_file.empty()) {
                const auto previous=load_state_record(previous_file);
                const auto& frame=std::get<WgcRecordSource>(previous.source).frame_id;
                if(previous.funds.value!=4 || frame!=previous_frame || frame==historical_frame)
                    throw Error("test_failed","Special view overwrote previous ordinary funds/source");
            }
            std::cout << "recognition: supported development special view passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_UNSUPPORTED",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto classified=analyze_capture_archive(sample,models);
            if(classified.category!="unknown" || classified.funds.status!="unknown" || classified.funds.value ||
               classified.stage.status!="unknown" || classified.stage.value || classified.remaining_time.status!="unknown" ||
               classified.remaining_time.value || classified.source.directory!=fs::absolute(sample) || classified.source.id.empty())
                throw Error("test_failed","Unsupported reviewed overlay/transition confirmed fields or lost its source");
            std::cout << "recognition: development unsupported view rejected passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_MENU",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto classified=analyze_capture_archive(sample,models);
            if(classified.category!="out_of_game" || classified.funds.status!="unknown" || classified.funds.value) throw Error("test_failed","Main menu recognized funds or was not recognized");
            std::cout << "recognition: development main menu passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_FUNDS_FOUR",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto observed=analyze_capture_archive(sample,models);
            if(observed.category!="ordinary_in_game" || observed.funds.status!="recognized" ||
               observed.funds.value!=4 || observed.funds.confidence<.95 || observed.source.id.empty() ||
               observed.funds.model_sha256.empty() || observed.funds.dictionary_sha256.empty())
                throw Error("test_failed","Development funds4 was not recognized with source and confidence");
            const auto funds_snapshot=load_state_record(save_state_record(observed,root/L"real-funds-states"));
            if(funds_snapshot.funds.value!=4 || funds_snapshot.funds.model_sha256!=observed.funds.model_sha256 || funds_snapshot.observation_status!="historical") throw Error("test_failed","Real funds snapshot lost value/provenance");
            std::cout << "recognition: development funds4 passed\n";
            if(observed.stage.status!="recognized" || observed.stage.value!="rest" || observed.remaining_time.value || observed.remaining_time.status!="unknown")
                throw Error("test_failed","Rest stage/time were not independently represented");
            auto without_icon=observed.source.capture;
            for(int y=890;y<936;++y) for(int x=1730;x<1776;++x)
                for(int channel=0;channel<3;++channel) without_icon.frame.rgb[(y*1920+x)*3+channel]=0;
            const auto iconless=save_capture(without_icon,root);
            const auto rejected=analyze_capture_archive(iconless.directory,models);
            if(rejected.category!="ordinary_in_game" || rejected.funds.status!="unknown" || rejected.funds.value)
                throw Error("test_failed","Funds numeral without yellow icon was accepted");
            std::cout << "recognition: synthetic missing funds icon rejected passed\n";
            auto unreadable=observed.source.capture;
            for(int y=890;y<936;++y) for(int x=1776;x<1836;++x)
                for(int channel=0;channel<3;++channel) unreadable.frame.rgb[(y*1920+x)*3+channel]=0;
            const auto blacked=save_capture(unreadable,root);
            const auto unknown=analyze_capture_archive(blacked.directory,models);
            if(unknown.category!="ordinary_in_game" || unknown.funds.status!="unknown" || unknown.funds.value ||
               unknown.funds.reason!="unreadable_funds" || unknown.source.id!=blacked.id)
                throw Error("test_failed","Unreadable funds did not remain unknown with its own source");
            std::cout << "recognition: synthetic unreadable funds remains ordinary with unknown field passed\n";
            auto extended=observed.source.capture;
            for(int y=900;y<920;++y) for(int x=1825;x<1830;++x) {
                const auto offset=(y*1920+x)*3;
                extended.frame.rgb[offset]=255;extended.frame.rgb[offset+1]=220;extended.frame.rgb[offset+2]=0;
            }
            const auto larger=save_capture(extended,root);
            const auto bounded=analyze_capture_archive(larger.directory,models);
            if(bounded.category!="ordinary_in_game" || bounded.funds.value || bounded.funds.status!="unknown")
                throw Error("test_failed","Extended funds glyph outside supported crop was accepted");
            std::cout << "recognition: synthetic extended funds layout rejected passed\n";



        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_FUNDS_ZERO",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto observed=analyze_capture_archive(sample,models);
            if(observed.category!="ordinary_in_game" || observed.funds.status!="recognized" || observed.funds.value!=0)
                throw Error("test_failed","Valid zero funds confused with unknown");
            std::cout << "recognition: development zero funds passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_COMBAT",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto observed=analyze_capture_archive(sample,models);
            if(observed.category!="ordinary_in_game" || observed.stage.value!="combat" || observed.remaining_time.value!=47 ||
               observed.remaining_time.status!="recognized" || observed.remaining_time.model_sha256.empty() || observed.funds.value)
                throw Error("test_failed","Combat stage/timer47/funds distinction failed");
            std::cout << "recognition: development combat timer47 and phase passed\n";
            auto unreadable_progress=observed.source.capture;
            for(int y=27;y<67;++y) for(int x=970;x<1041;++x) for(int channel=0;channel<3;++channel)
                unreadable_progress.frame.rgb[(y*1920+x)*3+channel]=0;
            const auto no_progress_archive=save_capture(unreadable_progress,root);
            const auto no_progress=analyze_capture_archive(no_progress_archive.directory,models);
            if(no_progress.category!="ordinary_in_game" || no_progress.stage.status!="unknown" || no_progress.stage.value ||
               no_progress.stage.reason!="unreadable_enemy_progress" || no_progress.remaining_time.value!=47 ||
               no_progress.funds.value || no_progress.source.id!=no_progress_archive.id)
                throw Error("test_failed","Unreadable enemy progress invented stage or corrupted independent timer/source");
            std::cout << "recognition: unreadable enemy progress leaves stage unknown and independently reads timer47 passed\n";
            auto unreadable=observed.source.capture;
            for(int y=50;y<160;++y) for(int x=1695;x<1835;++x)
                for(int channel=0;channel<3;++channel) unreadable.frame.rgb[(y*1920+x)*3+channel]=0;
            const auto blacked=save_capture(unreadable,root);
            const auto unknown=analyze_capture_archive(blacked.directory,models);
            if(unknown.category!="ordinary_in_game" || unknown.stage.value!="combat" || unknown.remaining_time.value || unknown.remaining_time.status!="unknown" || unknown.funds.value || unknown.source.id!=blacked.id)
                throw Error("test_failed","Unreadable timer corrupted independent stage/funds/source");
            const auto historical=load_state_record(save_state_record(unknown,root/L"states"));
            if(historical.stage.value!="combat" || historical.remaining_time.value || historical.observation_status!="historical")
                throw Error("test_failed","Unreadable timer persistence changed field validity");
            std::cout << "recognition: synthetic black TV keeps stage independent and timer unknown passed\n";
        }
        if(GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_WAITING",sample,32768)) {
            if(!GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) throw Error("test_failed","Missing MAA root");
            OcrModels models(maa);
            const auto observed=analyze_capture_archive(sample,models);
            if(observed.category!="ordinary_in_game" || observed.stage.value!="waiting" || observed.remaining_time.value!=28 || observed.funds.value)
                throw Error("test_failed","Finished waiting frame falsely became ongoing combat");
            std::cout << "recognition: development finished waiting phase passed\n";
            auto no_phase=observed.source.capture;
            for(int y=1109;y<1151;++y) for(int x=817;x<1195;++x)
                for(int channel=0;channel<3;++channel) no_phase.frame.rgb[(y*1920+x)*3+channel]=0;
            const auto missing=analyze_capture_archive(save_capture(no_phase,root).directory,models);
            if(missing.category!="ordinary_in_game" || missing.stage.status!="unknown" || missing.stage.value || missing.remaining_time.value!=28)
                throw Error("test_failed","Completed progress without phase banner became combat");
            std::cout << "recognition: completed enemy HUD alone does not imply ongoing combat passed\n";
        }
        auto expect_error = [&](const char* code, auto action) {
            try { action(); } catch(const Error& e) {
                if(e.code == code) return;
                throw Error("test_failed", std::string("Expected ") + code + ", received " + e.code);
            }
            throw Error("test_failed", std::string("Expected error: ") + code);
        };
        auto write = [&](std::string value) { std::ofstream f(saved.directory / L"metadata.json",std::ios::binary|std::ios::trunc); f << value; };
        auto changed = [&](const std::string& from, const std::string& to) {
            auto value=loaded.metadata_json; const auto pos=value.find(from);
            if(pos==std::string::npos) throw Error("test_failed","Fixture replacement not found");
            value.replace(pos,from.size(),to); write(value);
        };
        changed("2026-11-15T00:00:00.000Z", "2026-02-30T00:00:00.000Z");
        expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        std::cout << "recognition: invalid UTC timestamp rejected\n";
        changed("\"time\":\"1\"", "\"time\":\"\"");
        expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        std::cout << "recognition: empty source timestamp rejected\n";
        auto timing = [&](const std::string& time, const std::string& freshness, const std::string& age) {
            auto value=loaded.metadata_json;
            const auto start=value.find("\"source_frame\":");
            const auto end=value.find(",\"window\":",start);
            if(start==std::string::npos || end==std::string::npos) throw Error("test_failed","Timing fixture not found");
            value.replace(start,end-start,"\"source_frame\":{\"clock\":\"qpc\",\"unit\":\"100ns\",\"time\":"+time+"},\"frame_freshness\":\""+freshness+"\",\"frame_age_ms_at_archive_check\":"+age);
            write(value);
        };
        timing("null","fresh","2000");
        expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        std::cout << "recognition: contradictory source timing rejected\n";
        for(const auto& age : {"0", "1000"}) {
            timing("\"1\"","fresh",age);
            if(load_capture_archive(saved.directory).capture.frame.source_time_100ns!=1)
                throw Error("test_failed","Valid fresh timing lost source association");
        }
        timing("\"1\"","stale","1000.001");
        load_capture_archive(saved.directory);
        timing("null","unknown","null");
        if(load_capture_archive(saved.directory).capture.frame.source_time_100ns!=0)
            throw Error("test_failed","Null source timing did not remain unavailable");
        struct InvalidTiming { const char* time; const char* freshness; const char* age; };
        for(const auto& value : {
                InvalidTiming{"null","unknown","0"}, {"null","fresh","null"}, {"null","stale","null"},
                {"\"0\"","unknown","null"}, {"\"0\"","fresh","0"},
                {"\"1\"","unknown","null"}, {"\"1\"","unknown","0"}, {"\"1\"","fresh","null"},
                {"\"1\"","stale","1000"}, {"\"1\"","fresh","1000.001"}, {"\"1\"","fresh","-1"}}) {
            timing(value.time,value.freshness,value.age);
            expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        }
        std::cout << "recognition: source timing null/zero and freshness boundaries passed\n";
        changed("\"schema_version\":2,", "");
        expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        changed("\"schema_version\":2", "\"schema_version\":3");
        expect_error("archive_version", [&]{ load_capture_archive(saved.directory); });
        changed("\"width\":2", "\"width\":\"2\"");
        expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        changed("raw.png", "../raw.png");
        expect_error("archive_path", [&]{ load_capture_archive(saved.directory); });
        changed("\"format\":\"RGB8\"", "\"format\":\"RGBA8\"");
        expect_error("archive_image_format", [&]{ load_capture_archive(saved.directory); });
        changed("\"width\":2,\"height\":1,\"format\"", "\"width\":1,\"height\":1,\"format\"");
        expect_error("archive_image_dimensions", [&]{ load_capture_archive(saved.directory); });
        auto huge=loaded.metadata_json;
        for(std::size_t pos=0;(pos=huge.find("\"width\":2",pos))!=std::string::npos;pos+=13) huge.replace(pos,9,"\"width\":20000");
        write(huge);
        expect_error("archive_resource_limit", [&]{ load_capture_archive(saved.directory); });
        changed("\"hwnd\":123", "\"hwnd\":9007199254740992");
        expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        write("{broken"); expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        write(std::string("{\"x\":\"\xff\"}")); expect_error("archive_metadata_invalid", [&]{ load_capture_archive(saved.directory); });
        write(std::string(1024*1024+1,' ')); expect_error("archive_resource_limit", [&]{ load_capture_archive(saved.directory); });
        fs::remove(saved.directory / L"metadata.json"); expect_error("archive_metadata_missing", [&]{ load_capture_archive(saved.directory); });
        write(loaded.metadata_json);
        fs::rename(saved.directory / L"raw.png",saved.directory / L"original.png");
        expect_error("archive_image_missing", [&]{ load_capture_archive(saved.directory); });
        fs::copy_file(saved.directory / L"original.png", saved.directory / L"raw.png");
        { std::fstream png(saved.directory / L"raw.png",std::ios::in|std::ios::out|std::ios::binary); png.write("bad!",4); }
        expect_error("archive_image_invalid", [&]{ load_capture_archive(saved.directory); });
        fs::copy_file(saved.directory / L"original.png", saved.directory / L"raw.png",fs::copy_options::overwrite_existing);
        if(load_capture_archive(saved.directory).metadata_json != loaded.metadata_json)
            throw Error("test_failed","Reader modified original metadata");
        const auto renamed=root / L"copied-archive"; fs::rename(saved.directory,renamed);
        if(load_capture_archive(renamed).id != saved.id) throw Error("test_failed","Frame association depends on directory name");
        std::cout << "recognition: version/type/path/resource/missing/corrupt/dimension failures and repeated reads passed\n";
        return 0;
    } catch (const Error& e) { std::cerr << e.code << ": " << e.what() << '\n'; return 1; }
      catch (const std::exception& e) { std::cerr << "recognition test system exception: " << e.what() << '\n'; return 1; }
}
}
