#include "stronghold/observation.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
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
CombatStructureCounts count_combat_structure(const ReferenceView& view) {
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
    int visible_regions=0,dark_regions=0;
    for(int top : {320,580}) for(int left : {460,860,1260}) {
        const auto playfield=view.crop({Anchor::Center,Dock::Middle,left,top,183,180});
        int bright=0,edges=0;
        for(int y=0;y<180;y+=3) for(int x=0;x<180;x+=3) {
            const int value=(pixel(playfield,x,y,0)+pixel(playfield,x,y,1)+pixel(playfield,x,y,2))/3;
            const int next=(pixel(playfield,x+3,y,0)+pixel(playfield,x+3,y,1)+pixel(playfield,x+3,y,2))/3;
            if(value>60) ++bright;
            if(std::abs(value-next)>12) ++edges;
        }
        if(edges<80) continue;
        if(bright>=1800) ++visible_regions;
        else if(bright>=1000) ++dark_regions;
    }
    return {return_red,counter_white,ring_gray,visible_regions,dark_regions};
}
TransitionFlareCounts count_transition_flare(const ReferenceView& view) {
    // Earlier phase of the same reviewed transition: a compact white bloom in
    // the gap before the numeric progress crop, rather than the later long bar.
    const Region region{Anchor::Center,Dock::Top,905,35,115,25};
    const auto crop=view.crop(region);
    int bloom=0;
    for(int y=0;y<crop.height;++y) for(int x=940-region.x;x<970-region.x;++x) {
        const auto at=(static_cast<size_t>(y)*crop.width+x)*3;
        if(std::min({crop.rgb[at],crop.rgb[at+1],crop.rgb[at+2]})>200) ++bloom;
    }
    int max_bright_row=0;
    for(int y=0;y<crop.height;++y) {
        int bright=0;
        for(int x=0;x<crop.width;++x) {
            const auto at=(static_cast<size_t>(y)*crop.width+x)*3;
            if(std::min({crop.rgb[at],crop.rgb[at+1],crop.rgb[at+2]})>170) ++bright;
        }
        max_bright_row=std::max(max_bright_row,bright);
    }
    return {bloom,max_bright_row};
}
PhasePillCounts count_phase_pill(const ReferenceView& view) {
    // The top-center pill: the combat count prints its total in white, while the
    // start-of-combat icons and captions are drawn only in color.
    const auto pill=view.crop({Anchor::Center,Dock::Top,860,26,200,42});
    PhasePillCounts counts;
    for(std::size_t at=0;at<pill.rgb.size();at+=3) {
        const auto [low,high]=std::minmax({pill.rgb[at],pill.rgb[at+1],pill.rgb[at+2]});
        if(low>=130 && high-low<=40) ++counts.white;
        if(high>=150 && high-low>=90) ++counts.colored;
    }
    return counts;
}
int count_boss_bar_red(const ReferenceView& view) {
    // The boss bar replaces the round box. Its left end holds a red icon and red digits.
    const auto crop=view.crop({Anchor::Center,Dock::Top,600,10,110,60});
    int red=0;
    for(std::size_t at=0;at<crop.rgb.size();at+=3) {
        const int r=crop.rgb[at],g=crop.rgb[at+1],b=crop.rgb[at+2];
        if(r>=170 && g<=110 && b<=90 && r-g>=80) ++red;
    }
    return red;
}
struct CountdownCounts {
    bool (*is_ink)(int,int,int);
    int pixels=0;
    std::size_t glyph_runs=0;
    int first_ink_column=0, last_ink_column=0;
    std::vector<std::pair<int,int>> runs;  // first and last ink column of each glyph run
};
// The digits' saturated core is near RGB (0,255,197). Transition chevrons are dimmer.
bool countdown_green(int r,int g,int b) { return r<=45 && g>=205 && b>=150 && b<=216 && g-b>=30; }
// Near RGB (239,84,17). No other development frame has more than 59 such pixels in the digit crop.
bool countdown_orange(int r,int g,int b) { return r>=215 && g>=60 && g<=115 && b<=50; }
CountdownCounts count_countdown(const Frame& digits,bool (*is_ink)(int,int,int)) {
    CountdownCounts counts{is_ink};
    bool previous=false;
    for(int x=0;x<digits.width;++x) {
        int ink_in_column=0;
        for(int y=0;y<digits.height;++y) {
            const auto offset=(static_cast<std::size_t>(y)*digits.width+x)*3;
            if(is_ink(digits.rgb[offset],digits.rgb[offset+1],digits.rgb[offset+2])) ++ink_in_column;
        }
        counts.pixels+=ink_in_column;
        // A single matching pixel can be JPEG noise rather than part of a glyph.
        const bool column_has_ink=ink_in_column>=2;
        if(column_has_ink) {
            if(counts.glyph_runs==0) counts.first_ink_column=x;
            if(!previous) { ++counts.glyph_runs; counts.runs.push_back({x,x}); }
            counts.last_ink_column=x;
            counts.runs.back().second=x;
        }
        previous=column_has_ink;
    }
    return counts;
}

// A one has two saturated vertical strokes with a gap at the waist. Check the
// cores row by row so a clipped stroke cannot pass on its bounding box alone.
bool countdown_one(const Frame& digits,const CountdownCounts& counts,int first,int last) {
    for(int y=0;y<digits.height;++y) {
        int ink=0;
        for(int x=first;x<=last;++x) {
            const auto i=(static_cast<std::size_t>(y)*digits.width+x)*3;
            if(counts.is_ink(digits.rgb[i],digits.rgb[i+1],digits.rgb[i+2])) ++ink;
        }
        if(((y>=12 && y<=31) || (y>=49 && y<=68)) && ink<5) return false;
        if((y==9 || y==71) && ink<2) return false;
        if(y>=39 && y<=40 && ink>1) return false;
    }
    return true;
}

TextObservation read_countdown(NeuralTextRecognizer& characters,const Frame& digits,const CountdownCounts& counts,int padding) {
    if(counts.glyph_runs==0) return {};
    // Tight crops dropped leading ones in three-digit development frames.
    const int left=counts.glyph_runs==3 ? 0 : std::max(0,counts.first_ink_column-padding);
    const int right=counts.glyph_runs==3 ? digits.width : std::min(digits.width,counts.last_ink_column+1+padding);
    const auto whole=characters.read(digits,left,0,right-left,digits.height);
    if(counts.glyph_runs<2 || counts.glyph_runs>3) return whole;
    if(whole.confidence>=.95 && whole.text.size()==counts.glyph_runs &&
       whole.text.find_first_not_of("0123456789")==std::string::npos) return whole;

    // Right-aligned cells have a 48-pixel pitch. Only retry if a complete one
    // could have confused the model (merged, dropped or spurious characters).
    bool has_one=false;
    int expected_right=145-48*(static_cast<int>(counts.glyph_runs)-1);
    for(const auto& [first,last] : counts.runs) {
        const int width=last-first+1;
        if(std::abs(last-expected_right)>3) return whole;
        expected_right+=48;
        if(width>=34 && width<=39) continue;
        if(width<8 || width>9 || !countdown_one(digits,counts,first,last)) return whole;
        has_one=true;
    }
    if(!has_one) return whole;

    TextObservation result{"",1.0};
    for(const auto& [first,last] : counts.runs) {
        if(last-first+1<=9) {
            result.text+='1';
            continue;
        }
        const int start=std::max(0,first-padding);
        const int end=std::min(digits.width,last+1+padding);
        const auto digit=characters.read(digits,start,0,end-start,digits.height);
        if(digit.text.size()!=1 || digit.text[0]<'0' || digit.text[0]>'9' || digit.text=="1" ||
           !(digit.confidence>=.95)) return whole;
        result.text+=digit.text;
        result.confidence=std::min(result.confidence,digit.confidence);
    }
    return result;
}

int count_transition_chevron_pixels(const ReferenceView& view) {
    constexpr Region region{Anchor::Right,Dock::Top,1775,40,78,39};
    const auto crop=view.crop(region);
    constexpr int first_center=1777, tip_y=59, rise=25, run=13;
    constexpr int pitch=24, half_band=2;
    std::array<int,3> counts{};
    for(int y=0;y<crop.height;++y) {
        // Follow the two slanted arms to the tip, sampling a five-pixel band.
        const int distance=std::abs(region.y+y-tip_y);
        const int shift=((rise-distance)*run+rise/2)/rise;
        for(std::size_t arrow=0;arrow<counts.size();++arrow) {
            const int center=first_center-region.x+static_cast<int>(arrow)*pitch+shift;
            for(int x=center-half_band;x<=center+half_band;++x) {
                const auto at=(static_cast<std::size_t>(y)*crop.width+x)*3;
                const auto gap=at+3*(pitch/2);
                const int r=crop.rgb[at],g=crop.rgb[at+1],b=crop.rgb[at+2];
                const int gap_green=crop.rgb[gap+1]-crop.rgb[gap];
                if(g>=30 && g<205 && g-r>=10 && b-r>=7 && g-b>=4 && g-r>=gap_green+8)
                    ++counts[arrow];
            }
        }
    }
    // Require the contrast to repeat across all three arms.
    return *std::min_element(counts.begin(),counts.end());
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
Frame funds_glyphs(const ReferenceView& view,FundsLayoutCounts& layout) {
    // Layout guard for the yellow funds icon; never identify the white C counter as funds.
    const auto icon=view.crop({Anchor::Right,Dock::Bottom,1730,890,46,46});
    for(int y=0;y<icon.height;++y) for(int x=0;x<icon.width;++x) {
        const auto offset=(static_cast<size_t>(y)*icon.width+x)*3;
        const int r=icon.rgb[offset],g=icon.rgb[offset+1],b=icon.rgb[offset+2];
        if(r>=120 && g>=100 && b<=110 && r*2>=b*3 && g*10>=b*13) ++layout.yellow_icon_pixels;
    }
    // Right/bottom reference coordinates on the 1920x1200 grid. The amount is
    // between the icon (ends near 1767) and the tapered right rim (peaks at 1847).
    constexpr Region amount_region{Anchor::Right,Dock::Bottom,1770,890,130,46};
    constexpr int left=1772, top=896, right=1839, bottom=927;
    const auto amount=view.crop(amount_region);
    Frame glyphs{right-left,bottom-top,std::vector<std::uint8_t>((right-left)*(bottom-top)*3)};
    std::array<bool,right-left> ink{};
    for(int y=amount_region.y;y<amount_region.y+amount.height;++y) {
        // Follow the upper diagonal, vertical tip and lower diagonal of the rim.
        const int rim=std::min({1846,y+939,2762-y});
        // Beyond the rim is the game map, which can be as bright as the digits.
        const int end=std::min(amount_region.x+amount.width,rim+6);
        for(int x=amount_region.x;x<end;++x) {
            const auto offset=(static_cast<size_t>(y-amount_region.y)*amount.width+x-amount_region.x)*3;
            const int r=amount.rgb[offset],g=amount.rgb[offset+1],b=amount.rgb[offset+2];
            if(r<180 || g<160 || b>140 || r-b<70) continue;

            const bool in_rim_band=x>=rim-8 || y<top || y>=bottom;
            if(in_rim_band) continue;
            if(x<=left || x>=right-1 || y<=top || y>=bottom-1 || x==rim-9) {
                layout.outside_glyph=true;
                continue;
            }

            // Isolate the bright glyph pixels from the translucent background.
            const auto at=(static_cast<size_t>(y-top)*glyphs.width+x-left)*3;
            std::fill_n(glyphs.rgb.data()+at,3,std::uint8_t{255});
            ink[x-left]=true;
        }
    }
    // Require the OCR length to account for every separated run of glyph ink.
    bool previous=false;
    for(bool column : ink) {
        if(column && !previous) ++layout.glyph_runs;
        previous=column;
    }
    return glyphs;
}
int brightness(const Frame& frame,int x,int y) {
    const auto at=(static_cast<std::size_t>(y)*frame.width+x)*3;
    return std::max({frame.rgb[at],frame.rgb[at+1],frame.rgb[at+2]});
}

struct HeaderEdge { int segments=0, contrast=0; };

HeaderEdge header_edge(const Frame& frame,int x,int y,int spacing) {
    // The thin frame sits above a dark translucent band spanning the panel.
    HeaderEdge edge;
    for(int i=1;i<=6;++i) {
        const int column=x+i*spacing;
        const int outside=brightness(frame,column,y-7);
        const int inside=brightness(frame,column,y+7);
        if(inside<=58 && outside-inside>=14) {
            ++edge.segments;
            edge.contrast+=outside-inside;
        }
    }
    return edge;
}

int icon_outline(const Frame& frame,int x,int y) {
    // Compare the circumference with the pixels on either side of the ring.
    // The ring may be gray, partly colored or completely filled.
    constexpr std::array<std::array<int,2>,16> directions{{
        {100,0},{92,38},{71,71},{38,92},{0,100},{-38,92},{-71,71},{-92,38},
        {-100,0},{-92,-38},{-71,-71},{-38,-92},{0,-100},{38,-92},{71,-71},{92,-38}
    }};
    int points=0;
    for(auto [dx,dy] : directions) {
        const auto sample=[&](int r){return brightness(frame,x+dx*r/100,y+dy*r/100);};
        const int ring=std::max({sample(35),sample(37),sample(39)});
        if(ring>=61 && ring>=std::max(sample(27),sample(46))+12) ++points;
    }
    return points;
}

TextObservation read_covenant_activation(const ReferenceView& view,NeuralTextRecognizer& general) {
    // Search for the panel and its icon together. The icon sits near the head
    // of the panel, regardless of the HUD icon that was used to open it.
    const Region search{Anchor::Center,Dock::Top,190,164,1490,334};
    const auto image=view.crop(search);
    int best=0,best_x=0,best_y=0;
    for(int y=12;y<=186;y+=2) for(int x=30;x<=550;x+=2) {
        const int segments=header_edge(image,x,y,115).segments;
        if(segments<4) continue;
        const int outline=icon_outline(image,x+68,y+76);
        if(outline<7) continue;
        const int score=outline*7+segments;
        if(score>best) { best=score; best_x=x; best_y=y; }
    }
    if(best==0) return {};
    // This row contains an activation fraction even for covenants with no
    // layer chip. The nearby covenant title is outside the crop.
    return general.read(image,best_x+122,best_y+77,225,37);
}

// The role panel opens immediately left of the right-docked avatar.
constexpr Region rest_role_panel{Anchor::Right,Dock::Top,1118,180,590,205};
constexpr Region combat_role_panel{Anchor::Right,Dock::Bottom,1118,757,590,205};
RoleSkillHeading read_role_skill_heading(const ReferenceView& view,NeuralTextRecognizer& general,Region search) {
    const auto image=view.crop(search);
    HeaderEdge best;
    int top=0,first=0;
    for(int y=12;y<=75;++y) {
        const auto edge=header_edge(image,19,y,81);
        if(edge.segments>best.segments) first=y;
        if(edge.segments>best.segments || (edge.segments==best.segments && edge.contrast>best.contrast)) {
            best=edge;
            top=y;
        }
    }
    if(best.segments<4) return {};
    auto primary=general.read(image,46,top+72,347,37);
    // A scaled border can cover more than one row. The alternate crop
    // preserves brackets when OCR drops them near the edge of the main crop.
    auto alternate=first==top ? TextObservation{} : general.read(image,46,first+77,347,37);
    // The wide crop can lose the faint brackets while the panel fades.
    auto narrow=primary.confidence>=.95 && !primary.text.starts_with("【") && !primary.text.starts_with("[")
        ? general.read(image,40,top+72,200,37) : TextObservation{};
    return {std::move(primary),std::move(alternate),std::move(narrow)};
}

struct TextRegion { const char* name; Region region; };
constexpr auto text_regions=std::to_array<TextRegion>({
    {"loading_feedback",{Anchor::Center,Dock::Bottom,1086,1095,280,45}},
    {"loading_reconnect",{Anchor::Center,Dock::Bottom,850,1055,330,55}},
    {"difficulty_title",{Anchor::Right,Dock::Top,1535,34,275,46}},
    {"difficulty_start",{Anchor::Right,Dock::Bottom,1620,1080,240,65}},
    {"entry_database",{Anchor::Left,Dock::Top,178,297,170,42}},
    {"entry_objectives",{Anchor::Left,Dock::Bottom,225,892,142,44}},
    {"main_terminal",{Anchor::Right,Dock::Top,1290,228,200,111}},
    {"main_team",{Anchor::Right,Dock::Top,974,515,133,79}},
    {"information_leader",{Anchor::Right,Dock::Top,1522,485,232,42}},
    {"information_training_first",{Anchor::Right,Dock::Top,1488,671,283,39}},
    {"information_training_second",{Anchor::Right,Dock::Top,1488,747,283,39}},
    {"result_overlay",{Anchor::Center,Dock::Middle,905,545,364,68}},
    {"result_subtitle",{Anchor::Center,Dock::Middle,1034,616,164,43}},
    {"selected_attack_range",{Anchor::Left,Dock::Middle,190,503,96,31}},
    {"round_label",{Anchor::Center,Dock::Top,666,34,57,33}},
    {"rest_phase",{Anchor::Center,Dock::Top,940,30,112,36}},
    {"ready",{Anchor::Right,Dock::Top,1750,153,120,42}},
    {"refresh",{Anchor::Right,Dock::Bottom,1792,792,69,37}},
    {"shop_close",{Anchor::Right,Dock::Bottom,1735,1104,78,41}},
    {"combat_escape_control",{Anchor::Left,Dock::Top,47,137,80,43}},
    {"combat_view_control",{Anchor::Right,Dock::Bottom,1702,928,69,35}},
    {"combat_phase_animation",{Anchor::Center,Dock::Top,936,27,112,40}},
    {"waiting_phase",{Anchor::Center,Dock::Bottom,817,1109,378,42}},
    {"boss_progress",{Anchor::Center,Dock::Top,690,28,94,44}},
    {"settlement_title",{Anchor::Left,Dock::Middle,238,348,364,102}},
    {"settlement_level",{Anchor::Left,Dock::Middle,310,286,170,50}},
    {"skill_target_prompt",{Anchor::Center,Dock::Top,780,210,410,38}},
    {"boss_view_label",{Anchor::Center,Dock::Bottom,920,1022,80,34}},
    // Measured at 16:9 only, where the vertical dock makes no difference.
    {"custom_squad_tab",{Anchor::Left,Dock::Top,575,24,130,40}},
    {"custom_squad_slots_title",{Anchor::Center,Dock::Middle,815,190,345,60}},
    {"custom_squad_operators_hint",{Anchor::Right,Dock::Top,1235,62,360,42}},
});
static_assert(text_regions.size()==static_cast<std::size_t>(TextAnchor::Count));
int count_bright_label(const ReferenceView& view,TextAnchor label) {
    // Text stays readable long after its page is dimmed or starts fading to black.
    const auto crop=view.crop(text_regions[static_cast<std::size_t>(label)].region);
    int bright=0;
    for(std::size_t at=0;at<crop.rgb.size();at+=3)
        if(std::min({crop.rgb[at],crop.rgb[at+1],crop.rgb[at+2]})>=150) ++bright;
    return bright;
}
}

const char* text_anchor_name(TextAnchor anchor) {
    return text_regions[static_cast<std::size_t>(anchor)].name;
}

ScreenObservations observe(const ReferenceView& view, OcrModels& models) {
    ScreenObservations result;
    auto& general=models.general();
    result.runtime_version=general.runtime_version;
    result.general_model={general.model_sha256,general.dictionary_sha256};
    models.for_each_read(text_regions.size(),[&](std::size_t index) {
        result.text[index]=read_crop(general,view,text_regions[index].region);
    });
    result.covenant_activation=read_covenant_activation(view,general);
    result.rest_role_skill=read_role_skill_heading(view,general,rest_role_panel);
    result.combat_role_skill=read_role_skill_heading(view,general,combat_role_panel);
    result.combat_structure=count_combat_structure(view);
    result.transition_flare=count_transition_flare(view);
    result.phase_pill=count_phase_pill(view);
    result.entry_bright_pixels=count_bright_label(view,TextAnchor::EntryObjectives);
    result.round_label_bright_pixels=count_bright_label(view,TextAnchor::RoundLabel);
    result.boss_bar_red_pixels=count_boss_bar_red(view);
    result.transition_chevron_pixels=count_transition_chevron_pixels(view);

    auto& characters=models.characters();
    result.character_model={characters.model_sha256,characters.dictionary_sha256};
    // The general model can be uncertain about a clear enemy count, such as 0/10 at .945.
    const auto read_uncertain_count=[&](TextAnchor anchor) -> TextObservation {
        const auto& reading=result.text_at(anchor);
        if(reading.confidence>=.95 || reading.text.find('/')==std::string::npos) return {};
        return read_crop(characters,view,text_regions[static_cast<std::size_t>(anchor)].region);
    };
    result.rest_phase_characters=read_uncertain_count(TextAnchor::RestPhase);
    result.boss_progress_characters=read_uncertain_count(TextAnchor::BossProgress);
    const auto amount=funds_glyphs(view,result.funds_layout);
    if(result.funds_layout.glyph_runs>0) result.funds_digits=characters.read(amount,0,0,amount.width,amount.height);
    const auto face=timer_face(view);
    result.tv_timer=characters.read(face,0,0,face.width,face.height);
    // The digit crop ends above the COUNTDOWN caption and left of the gauge.
    const auto countdown=view.crop({Anchor::Right,Dock::Top,1641,33,151,79});
    auto countdown_counts=count_countdown(countdown,countdown_green);
    result.countdown_green_pixels=countdown_counts.pixels;
    if(!result.countdown_present()) {
        const auto orange=count_countdown(countdown,countdown_orange);
        result.countdown_orange_pixels=orange.pixels;
        if(result.countdown_present()) countdown_counts=orange;
    }
    result.countdown_glyph_runs=countdown_counts.glyph_runs;
    constexpr int countdown_ocr_padding=7;
    if(result.countdown_present())
        result.countdown_digits=read_countdown(characters,countdown,countdown_counts,countdown_ocr_padding);
    // Cover both the gray pill and cyan folder, clear of the round label to their left.
    result.round_digits=read_crop(characters,view,{Anchor::Center,Dock::Top,716,27,61,39});
    // The box edges can lower the confidence of a clear digit. No single crop avoids this for every number.
    if(!result.round_digits.text.empty() && result.round_digits.confidence<.95)
        result.round_digits_inner=read_crop(characters,view,{Anchor::Center,Dock::Top,724,30,45,33});
    return result;
}
}
