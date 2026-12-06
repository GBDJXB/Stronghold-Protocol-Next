#include "stronghold/analysis.hpp"
#include <regex>
#include <algorithm>
#include <cmath>
namespace stronghold {
bool supported_layout(int width, int height) {
    // Measured: 4:3 (1440x1080) through 2558x1343. Below UI scale 0.75 the
    // exact-text rejection guards lose confidence before the positive anchors do.
    return width>0 && height>0 &&
        std::int64_t{width}*3>=std::int64_t{height}*4 && std::int64_t{width}*1343<=std::int64_t{height}*2558 &&
        std::min(width/1920.0,height/1080.0)>=.75;
}
ReferenceView::ReferenceView(const Frame& source) : source(&source) {
    if(source.width<=0 || source.height<=0 ||
       source.rgb.size()!=static_cast<size_t>(source.width)*source.height*3)
        throw Error("recognition_input","Invalid reference view source frame");
    // Measured game layout scale min(W/1920, H/1080): width-bound when narrower than 16:9.
    if(std::int64_t{source.width}*1080<=std::int64_t{source.height}*1920) { numerator=source.width; denominator=1920; }
    else { numerator=source.height; denominator=1080; }
}
Frame ReferenceView::crop(Region region) const {
    // Spare client space in grid units, where one reference pixel spans 2*numerator units.
    const std::int64_t spare_x=std::int64_t{source->width}*denominator-1920*numerator;
    const std::int64_t spare_y=std::int64_t{source->height}*denominator-1200*numerator;
    const std::int64_t offset_x=region.anchor==Anchor::Left ? 0 : region.anchor==Anchor::Center ? spare_x : 2*spare_x;
    const std::int64_t offset_y=region.dock==Dock::Top ? 0 : region.dock==Dock::Middle ? spare_y : 2*spare_y;
    const std::int64_t pixel=2*denominator, step=2*numerator;
    const std::int64_t left=region.x*step+offset_x, top=region.y*step+offset_y;
    const std::int64_t right=left+region.width*step, bottom=top+region.height*step;
    if(region.width<=0 || region.height<=0 || left<0 || top<0 ||
       right>source->width*pixel || bottom>source->height*pixel)
        throw Error("recognition_input","Reference region leaves the source frame");

    const auto row_bytes=static_cast<size_t>(region.width)*3;
    Frame target{region.width,region.height,std::vector<std::uint8_t>(row_bytes*region.height)};
    if(numerator==denominator && left%pixel==0 && top%pixel==0) {
        const auto x=static_cast<size_t>(left/pixel), y=static_cast<size_t>(top/pixel);
        for(int row=0;row<region.height;++row)
            std::copy_n(source->rgb.data()+((y+row)*source->width+x)*3,row_bytes,target.rgb.data()+row*row_bytes);
        return target;
    }
    const double area=static_cast<double>(step*step);
    for(int y=0;y<region.height;++y) for(int x=0;x<region.width;++x) {
        const std::int64_t x0=left+x*step, x1=x0+step, y0=top+y*step, y1=y0+step;
        const auto end_x=static_cast<int>((x1+pixel-1)/pixel), end_y=static_cast<int>((y1+pixel-1)/pixel);
        double sums[3]{};
        for(auto sy=static_cast<int>(y0/pixel);sy<end_y;++sy) {
            const auto height=std::min(y1,(sy+1)*pixel)-std::max(y0,sy*pixel);
            for(auto sx=static_cast<int>(x0/pixel);sx<end_x;++sx) {
                const auto width=std::min(x1,(sx+1)*pixel)-std::max(x0,sx*pixel);
                const auto weight=static_cast<double>(height*width);
                const auto at=(static_cast<size_t>(sy)*source->width+sx)*3;
                for(int c=0;c<3;++c) sums[c]+=source->rgb[at+c]*weight;
            }
        }
        const auto at=y*row_bytes+static_cast<size_t>(x)*3;
        for(int c=0;c<3;++c) target.rgb[at+c]=static_cast<std::uint8_t>(std::clamp(std::lround(sums[c]/area),0L,255L));
    }
    return target;
}
namespace {
TextObservation read_crop(NeuralTextRecognizer& recognizer,const ReferenceView& view,Region region) {
    const auto crop=view.crop(region);
    return recognizer.read(crop,0,0,crop.width,crop.height);
}
// Visibility guards for the reviewed 1920x1200 control layout. These are
// deterministic, uncalibrated structural heuristics, not category probabilities.
bool visible_combat_structure(const ReferenceView& view,std::vector<std::string>& evidence) {
    auto pixel=[](const Frame& crop,int x,int y,int c){return crop.rgb[(static_cast<size_t>(y)*crop.width+x)*3+c];};
    int return_red=0,counter_white=0,ring_gray=0;
    const auto return_box=view.crop({Anchor::Left,Dock::Top,33,25,105,95});
    for(int y=0;y<return_box.height;++y) for(int x=0;x<return_box.width;++x)
        if(pixel(return_box,x,y,0)>70 && pixel(return_box,x,y,0)>pixel(return_box,x,y,1)*2 &&
           pixel(return_box,x,y,0)>pixel(return_box,x,y,2)*2) ++return_red;
    const auto counter_box=view.crop({Anchor::Right,Dock::Bottom,1748,1025,50,53});
    for(int y=0;y<counter_box.height;++y) for(int x=0;x<counter_box.width;++x)
        if(std::min({pixel(counter_box,x,y,0),pixel(counter_box,x,y,1),pixel(counter_box,x,y,2)})>210) ++counter_white;
    const Region ring_region{Anchor::Right,Dock::Bottom,1780,866,128,128};
    const auto ring=view.crop(ring_region);
    for(int i=0;i<64;++i) {
        const double angle=i*6.283185307179586/64;
        const int x=1844-ring_region.x+static_cast<int>(61*std::cos(angle));
        const int y=930-ring_region.y+static_cast<int>(61*std::sin(angle));
        const int lo=std::min({pixel(ring,x,y,0),pixel(ring,x,y,1),pixel(ring,x,y,2)});
        const int hi=std::max({pixel(ring,x,y,0),pixel(ring,x,y,1),pixel(ring,x,y,2)});
        if(lo>=80 && hi-lo<=35) ++ring_gray;
    }
    // Require visible local contrast throughout the playfield, rather than a
    // surviving HUD above a black, flat, heavily dimmed or covered playfield.
    int visible_regions=0;
    for(int top : {320,580}) for(int left : {460,860,1260}) {
        const auto playfield=view.crop({Anchor::Center,Dock::Middle,left,top,183,180});
        int bright=0,edges=0;
        for(int y=0;y<180;y+=3) for(int x=0;x<180;x+=3) {
            const int value=(pixel(playfield,x,y,0)+pixel(playfield,x,y,1)+pixel(playfield,x,y,2))/3;
            const int next=(pixel(playfield,x+3,y,0)+pixel(playfield,x+3,y,1)+pixel(playfield,x+3,y,2))/3;
            if(value>60) ++bright;
            if(std::abs(value-next)>12) ++edges;
        }
        if(bright>=1800 && edges>=80) ++visible_regions;
    }
    evidence.push_back("combat_structure_return_red="+std::to_string(return_red)+";counter_white="+std::to_string(counter_white)+
        ";view_ring="+std::to_string(ring_gray)+";visible_playfield_regions="+std::to_string(visible_regions));
    return return_red>=3000 && counter_white>=250 && ring_gray>=48 && visible_regions==6;
}
bool transition_flare(const ReferenceView& view) {
    // Earlier phase of the same reviewed transition: a compact white bloom in
    // the gap before the numeric progress crop, rather than the later long bar.
    const Region region{Anchor::Center,Dock::Top,905,35,115,25};
    const auto crop=view.crop(region);
    int bloom=0;
    for(int y=0;y<crop.height;++y) for(int x=940-region.x;x<970-region.x;++x) {
        const auto at=(static_cast<size_t>(y)*crop.width+x)*3;
        if(std::min({crop.rgb[at],crop.rgb[at+1],crop.rgb[at+2]})>200) ++bloom;
    }
    if(bloom>=50) return true;
    for(int y=0;y<crop.height;++y) {
        int bright=0;
        for(int x=0;x<crop.width;++x) {
            const auto at=(static_cast<size_t>(y)*crop.width+x)*3;
            if(std::min({crop.rgb[at],crop.rgb[at+1],crop.rgb[at+2]})>170) ++bright;
        }
        if(bright>=40) return true;
    }
    return false;
}
// Fixed 1920x1200 TV face geometry: TL, BL, BR, TR. Bilinear quad
// rectification is deterministic pixel preprocessing, never digit inference.
Frame timer_face(const ReferenceView& view) {
    const Region region{Anchor::Right,Dock::Top,1700,60,125,90};
    const auto source=view.crop(region);
    Frame target{100,54,std::vector<std::uint8_t>(100*54*3)};
    for(int y=0;y<54;++y) for(int x=0;x<100;++x) {
        const double u=(x+.5)/100, v=(y+.5)/54;
        const double sx=(1-u)*(1-v)*1720+(1-u)*v*1705+u*v*1805+u*(1-v)*1821-.5;
        const double sy=(1-u)*(1-v)*63+(1-u)*v*117+u*v*145+u*(1-v)*88-.5;
        // Translate only the indices to preserve the original floating-point interpolation weights.
        const int reference_x=static_cast<int>(sx),reference_y=static_cast<int>(sy);
        const double fx=sx-reference_x,fy=sy-reference_y;
        const int x0=reference_x-region.x,y0=reference_y-region.y;
        for(int c=0;c<3;++c) {
            auto pixel=[&](int px,int py){return source.rgb[(static_cast<size_t>(py)*source.width+px)*3+c];};
            const double top=pixel(x0,y0)*(1-fx)+pixel(x0+1,y0)*fx;
            const double bottom=pixel(x0,y0+1)*(1-fx)+pixel(x0+1,y0+1)*fx;
            target.rgb[(y*100+x)*3+c]=static_cast<std::uint8_t>(std::clamp(std::lround(top*(1-fy)+bottom*fy),0L,255L));
        }
    }
    return target;
}
}

Analysis analyze_capture_archive(const fs::path& directory, const fs::path& maa_root) {
    return analyze_capture(load_capture_archive(directory),maa_root);
}

Analysis analyze_capture(LoadedCapture source, const fs::path& maa_root) {
    Analysis result; result.source = std::move(source);
    const auto& frame = result.source.capture.frame;
    if(!supported_layout(frame.width,frame.height)) {
        result.reason = "unsupported_dimensions"; return result;
    }
    const ReferenceView view(frame);
    NeuralTextRecognizer recognizer(maa_root);
    result.runtime_version = recognizer.runtime_version;
    result.model_sha256 = recognizer.model_sha256;
    result.dictionary_sha256 = recognizer.dictionary_sha256;
    // Loading feedback can retain perfectly readable menu anchors underneath.
    const auto feedback=read_crop(recognizer,view,{Anchor::Center,Dock::Bottom,1086,1095,280,45});
    result.evidence.push_back("loading_feedback="+feedback.text+";confidence="+std::to_string(feedback.confidence));
    if(feedback.confidence>=.9 && feedback.text.find("正在提交反馈")!=std::string::npos) {
        result.reason="unsupported_loading_feedback"; return result;
    }
    const auto reconnect=read_crop(recognizer,view,{Anchor::Center,Dock::Bottom,850,1055,330,55});
    result.evidence.push_back("loading_reconnect="+reconnect.text+";confidence="+std::to_string(reconnect.confidence));
    if(reconnect.confidence>=.9 && reconnect.text.find("等待重新连接中")!=std::string::npos) {
        result.reason="unsupported_reconnect_overlay"; return result;
    }
    const auto title = read_crop(recognizer,view,{Anchor::Right,Dock::Top,1535,34,275,46});
    const auto start = read_crop(recognizer,view,{Anchor::Right,Dock::Bottom,1620,1080,240,65});
    result.evidence.push_back("difficulty_title="+title.text+";confidence="+std::to_string(title.confidence));
    result.evidence.push_back("difficulty_start="+start.text+";confidence="+std::to_string(start.confidence));
    if(title.text == "请选择模拟难度" && title.confidence >= .95 &&
       start.text == "开始模拟" && start.confidence >= .95) {
        result.category = "out_of_game"; result.reason = "difficulty_selection_text";
    } else {
        auto read = [&](const char* name,Region region) {
            auto value=read_crop(recognizer,view,region);
            result.evidence.push_back(std::string(name)+"="+value.text+";confidence="+std::to_string(value.confidence));
            return value;
        };
        const auto database=read("entry_database",{Anchor::Left,Dock::Top,178,297,170,42});
        const auto objectives=read("entry_objectives",{Anchor::Left,Dock::Bottom,225,892,142,44});
        if(database.text=="协议数据库" && database.confidence>=.95 &&
           objectives.text=="关键目标" && objectives.confidence>=.95) {
            result.category="out_of_game"; result.reason="protocol_entry_text_anchors"; return result;
        }
        const auto terminal=read("main_terminal",{Anchor::Right,Dock::Top,1290,228,200,111});
        const auto team=read("main_team",{Anchor::Right,Dock::Top,974,515,133,79});
        if(terminal.text=="终端" && terminal.confidence>=.8 && team.text=="编队" && team.confidence>=.9) {
            result.category="out_of_game"; result.reason="main_menu_text_anchors"; return result;
        }
        const auto info_core=read("information_core",{Anchor::Left,Dock::Top,108,192,165,49});
        const auto info_additional=read("information_additional",{Anchor::Left,Dock::Top,108,507,165,48});
        const auto info_leader=read("information_leader",{Anchor::Right,Dock::Top,1594,485,160,42});
        if(info_core.text=="核心盟约" && info_core.confidence>=.95 &&
           info_additional.text=="附加盟约" && info_additional.confidence>=.95 &&
           info_leader.text=="敌方领袖" && info_leader.confidence>=.95) {
            result.category="special_in_game"; result.special_view="information";
            result.reason="information_text_anchors"; return result;
        }
        const auto info_element=read("information_element",{Anchor::Right,Dock::Top,1560,671,211,39});
        const auto info_hidden=read("information_hidden",{Anchor::Right,Dock::Top,1560,747,211,39});
        if(info_leader.text=="敌方领袖" && info_leader.confidence>=.95 &&
           info_element.text=="特训敌人·元素" && info_element.confidence>=.95 &&
           info_hidden.text=="特训敌人·隐匿" && info_hidden.confidence>=.95) {
            result.category="special_in_game"; result.special_view="information";
            result.reason="scrolled_information_text_anchors"; return result;
        }
        const auto result_title=read("result_overlay",{Anchor::Center,Dock::Middle,1025,548,244,65});
        const auto result_subtitle=read("result_subtitle",{Anchor::Center,Dock::Middle,1034,616,164,43});
        if(result_title.confidence>=.8 && result_title.text=="作战结束" &&
           result_subtitle.confidence>=.8 && result_subtitle.text.find("完美作战")!=std::string::npos) {
            result.category="special_in_game"; result.special_view="result";
            result.reason="result_text_anchors"; return result;
        }
        if((result_title.confidence>=.8 && result_title.text.find("作战结束")!=std::string::npos) ||
           (result_subtitle.confidence>=.8 && result_subtitle.text.find("完美作战")!=std::string::npos)) {
            result.reason="unsupported_result_overlay"; return result;
        }
        const auto attack_range=read("selected_attack_range",{Anchor::Left,Dock::Middle,190,503,96,31});
        if(attack_range.text=="攻击范围" && attack_range.confidence>=.95) {
            result.reason="unsupported_selected_operator"; return result;
        }
        const auto resource=read("tooltip_resource",{Anchor::Center,Dock::Top,1162,248,99,41});
        if(resource.text=="天空盒" && resource.confidence>=.95) {
            result.reason="unsupported_resource_tooltip"; return result;
        }
        const auto protection=read("tooltip_protection",{Anchor::Center,Dock::Top,1478,200,119,36});
        if(protection.text=="保护目标" && protection.confidence>=.95) {
            result.reason="unsupported_goal_tooltip"; return result;
        }
        const auto layers=read("tooltip_layers",{Anchor::Center,Dock::Top,1419,260,91,37});
        if(layers.confidence>=.95 && layers.text.find("层数")!=std::string::npos) {
            result.reason="unsupported_covenant_tooltip"; return result;
        }
        const auto round=read("round_label",{Anchor::Center,Dock::Top,666,34,57,33});
        const auto rest=read("rest_phase",{Anchor::Center,Dock::Top,940,30,112,36});
        const auto ready=read("ready",{Anchor::Right,Dock::Top,1750,153,120,42});
        const auto refresh=read("refresh",{Anchor::Right,Dock::Bottom,1792,792,69,37});
        const auto close=read("shop_close",{Anchor::Right,Dock::Bottom,1735,1104,78,41});
        if(round.text=="回合" && round.confidence>=.95 && rest.text=="休息一下" && rest.confidence>=.95 &&
           ready.text=="准备就绪" && ready.confidence>=.95 && close.confidence>=.95 &&
           ((refresh.text=="刷新" && refresh.confidence>=.95 && close.text=="收起") || close.text=="展开")) {
            result.category="ordinary_in_game"; result.reason="stable_rest_text_anchors";
            result.stage={"recognized", "rest", rest.confidence, "stable_rest_phase_text", rest.text, result.model_sha256, result.dictionary_sha256};
            result.remaining_time.reason="no_supported_visible_timer";
            if(close.text=="展开") { result.funds.reason="shop_collapsed"; return result; }
            NeuralTextRecognizer numeric_recognizer(maa_root,TextModel::Characters);
            result.funds.model_sha256=numeric_recognizer.model_sha256;
            result.funds.dictionary_sha256=numeric_recognizer.dictionary_sha256;
            const auto funds=read_crop(numeric_recognizer,view,{Anchor::Right,Dock::Bottom,1776,890,44,46});
            result.evidence.push_back("funds="+funds.text+";confidence="+std::to_string(funds.confidence));
            result.funds.raw_text=funds.text;
            result.funds.confidence=funds.confidence;
            result.funds.reason="unreadable_funds";
            // Layout guard for the yellow funds icon; never identify the white C counter as funds.
            const auto icon=view.crop({Anchor::Right,Dock::Bottom,1730,890,46,46});
            int yellow_pixels=0;
            for(int y=0;y<icon.height;++y) for(int x=0;x<icon.width;++x) {
                const auto offset=(static_cast<size_t>(y)*icon.width+x)*3;
                const int r=icon.rgb[offset],g=icon.rgb[offset+1],b=icon.rgb[offset+2];
                if(r>=120 && g>=100 && b<=110 && r*2>=b*3 && g*10>=b*13) ++yellow_pixels;
            }
            result.evidence.push_back("funds_yellow_icon_pixels="+std::to_string(yellow_pixels));
            // Only a single gold numeral in this layout is currently supported.
            // Inspect the full right-hand amount space and crop border to reject clipped/extra glyphs.
            const Region amount_region{Anchor::Right,Dock::Bottom,1772,890,128,46};
            const auto amount=view.crop(amount_region);
            bool outside_glyph=false;
            for(int y=0;y<amount.height;++y) for(int x=0;x<amount.width;++x) {
                if(x>=1778-amount_region.x && x<1816-amount_region.x &&
                   y>=896-amount_region.y && y<931-amount_region.y) continue;
                const auto offset=(static_cast<size_t>(y)*amount.width+x)*3;
                const int r=amount.rgb[offset],g=amount.rgb[offset+1],b=amount.rgb[offset+2];
                if(r>=180 && g>=160 && b<=140 && r-b>=70) outside_glyph=true;
            }
            if(yellow_pixels<200) result.funds.reason="funds_icon_not_supported";
            else if(outside_glyph) result.funds.reason="unsupported_funds_extent";
            else if(std::regex_match(funds.text,std::regex("[0-9]")) && funds.confidence>=.95) {
                result.funds.status="recognized";
                result.funds.value=std::stoi(funds.text);
                result.funds.reason="stable_rest_funds_text";
            }

        } else {
            const auto escape=read("combat_escape_control",{Anchor::Left,Dock::Top,47,137,80,43});
            const auto view_control=read("combat_view_control",{Anchor::Right,Dock::Bottom,1702,928,69,35});
            const auto phase_animation=read("combat_phase_animation",{Anchor::Center,Dock::Top,936,27,112,40});
            const auto progress=read("enemy_progress",{Anchor::Center,Dock::Top,970,27,71,40});
            if(transition_flare(view) || (phase_animation.confidence>=.9 && phase_animation.text.find("开始作战")!=std::string::npos)) {
                result.reason="unsupported_combat_transition_animation"; return result;
            }
            if(round.text=="回合" && round.confidence>=.95 &&
               escape.text=="ESC" && escape.confidence>=.95 && view_control.text=="查看" && view_control.confidence>=.95 &&
               visible_combat_structure(view,result.evidence)) {
                result.category="ordinary_in_game"; result.reason="reviewed_combat_control_and_playfield_structure";
                const auto waiting=read("waiting_phase",{Anchor::Center,Dock::Bottom,817,1109,378,42});
                result.stage={"unknown",{},progress.confidence,"unreadable_enemy_progress",progress.text,result.model_sha256,result.dictionary_sha256};
                if(std::regex_match(progress.text,std::regex("[0-9]{1,3}/[0-9]{1,3}")) && progress.confidence>=.95) {
                    const auto slash=progress.text.find('/');
                    if(std::stoi(progress.text.substr(0,slash))<std::stoi(progress.text.substr(slash+1)))
                        result.stage={"recognized","combat",progress.confidence,"unfinished_enemy_progress_anchors",progress.text,result.model_sha256,result.dictionary_sha256};
                    else result.stage.reason="completed_enemy_progress_without_phase_anchor";
                }
                if(waiting.text=="作战结束,等待队友完成作战" && waiting.confidence>=.95)
                    result.stage={"recognized","waiting",waiting.confidence,"finished_waiting_text",waiting.text,result.model_sha256,result.dictionary_sha256};
                NeuralTextRecognizer numeric_recognizer(maa_root,TextModel::Characters);
                result.remaining_time.model_sha256=numeric_recognizer.model_sha256;
                result.remaining_time.dictionary_sha256=numeric_recognizer.dictionary_sha256;
                const auto face=timer_face(view);
                const auto timer=numeric_recognizer.read(face,0,0,face.width,face.height);
                result.evidence.push_back("tv_timer_quad="+timer.text+";confidence="+std::to_string(timer.confidence));
                result.remaining_time.raw_text=timer.text; result.remaining_time.confidence=timer.confidence;
                result.remaining_time.reason="unreadable_tv_timer";
                if(std::regex_match(timer.text,std::regex("[0-9]{1,3}")) && timer.confidence>=.95) {
                    result.remaining_time.status="recognized";result.remaining_time.value=std::stoi(timer.text);
                    result.remaining_time.reason="rectified_tv_seconds_text";
                }

            } else result.reason="insufficient_supported_text";
        }
    }
    return result;
}
}
