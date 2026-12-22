#include "stronghold/covenant_layers.hpp"
#include "stronghold/observation.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
namespace stronghold {
namespace {
// 1920x1080 reference pixels around a ring center; the ring row is at y 132.
constexpr int count_half_width=27, count_top=149, count_height=21;
constexpr int name_half_width=48, name_top=173, name_height=27;
constexpr int max_count=999;
// Numbers sit within 0.6 px of the ring center; a lost digit moves the middle by 3 px or more.
constexpr double max_count_offset=1.5;
// Recorded orange numbers have 83 or more orange pixels. Ten pixels of a color the glyphs do not use stop the read.
constexpr int min_orange_pixels=10;

// Captions are Chinese characters only. Map texture beside one can read as a letter or digit.
bool readable_name(const TextObservation& name) {
    if(name.confidence<.95 || name.text.empty()) return false;
    const auto text=wide(name.text);
    return std::all_of(text.begin(),text.end(),[](wchar_t character) { return character>=0x4E00 && character<=0x9FFF; });
}
}

CovenantCountInk covenant_count_ink(const ReferenceView& view,double center) {
    const auto x=static_cast<int>(std::lround(center))-count_half_width;
    const auto crop=view.crop({Anchor::Center,Dock::Top,x,count_top,2*count_half_width,count_height});
    const auto pixel_count=static_cast<std::size_t>(crop.width)*crop.height;
    std::vector<bool> light(pixel_count), orange(pixel_count);
    int light_pixels=0, orange_pixels=0, warm_light_pixels=0;
    for(std::size_t at=0;at<pixel_count;++at) {
        const int r=crop.rgb[3*at],g=crop.rgb[3*at+1],b=crop.rgb[3*at+2];
        // Orange numbers are drawn near (200,200,20); the ring stroke is cyan and the strip behind it dark.
        if(r>=150 && g>=120 && b<=100 && r-b>=100) {
            orange[at]=true;
            ++orange_pixels;
        }
        // Digits are white on an active covenant and light gray otherwise; the gray stroke is darker.
        if(std::min({r,g,b})<140 || std::max({r,g,b})-std::min({r,g,b})>40) continue;
        light[at]=true;
        ++light_pixels;
        // Recorded light digits have no pixel this warm, so it belongs to a fading orange number.
        if(r-b>=20) ++warm_light_pixels;
    }
    CovenantCountInk ink;
    ink.temporary=orange_pixels>=min_orange_pixels;
    const auto& mask=ink.temporary ? orange : light;
    ink.pixels=ink.temporary ? orange_pixels : light_pixels;
    ink.other_pixels=ink.temporary ? light_pixels : orange_pixels+warm_light_pixels;
    ink.glyphs={crop.width,crop.height,std::vector<std::uint8_t>(crop.rgb.size())};
    std::vector<bool> columns(static_cast<std::size_t>(crop.width));
    for(int y=0;y<crop.height;++y) for(int column=0;column<crop.width;++column) {
        const auto at=static_cast<std::size_t>(y)*crop.width+column;
        if(!mask[at]) continue;
        if(y==0 || y==crop.height-1) ink.touches_edge=true;
        std::fill_n(ink.glyphs.rgb.data()+3*at,3,std::uint8_t{255});
        columns[static_cast<std::size_t>(column)]=true;
    }
    bool previous=false;
    for(const bool column : columns) {
        if(column && !previous) ++ink.glyph_runs;
        previous=column;
    }
    if(columns.front() || columns.back()) ink.touches_edge=true;
    if(ink.pixels>0) {
        const auto first=std::find(columns.begin(),columns.end(),true)-columns.begin();
        const auto last=columns.rend()-std::find(columns.rbegin(),columns.rend(),true);
        ink.offset=x+static_cast<double>(first+last)/2-center;
    }
    return ink;
}

CovenantLayers parse_covenant_layers(double center,const TextObservation& name,
                                     const CovenantCountInk& ink,const TextObservation& count) {
    CovenantLayers result{center,name.text,name.confidence,{},{},count.text,count.confidence};
    if(!readable_name(name)) {
        result.reason=CovenantLayersReason::UnreadableName;
    } else if(ink.other_pixels>=min_orange_pixels) {
        result.reason=CovenantLayersReason::UnreadableCount;
    } else if(ink.pixels==0) {
        result.reason=CovenantLayersReason::NoCount;
    } else {
        result.reason=CovenantLayersReason::UnreadableCount;
        int value=0;
        const auto* end=count.text.data()+count.text.size();
        const auto parsed=std::from_chars(count.text.data(),end,value);
        if(!ink.touches_edge && std::abs(ink.offset)<=max_count_offset && count.confidence>=.95 && count.text.size()==ink.glyph_runs &&
           parsed.ec==std::errc{} && parsed.ptr==end && value>=0 && value<=max_count &&
           std::to_string(value)==count.text) {
            if(ink.temporary) {
                result.layers_with_temporary=value;
                result.reason=CovenantLayersReason::TemporaryDigits;
            } else {
                result.layers=value;
                result.reason=CovenantLayersReason::CountDigits;
            }
        }
    }
    return result;
}

std::vector<CovenantLayers> read_covenant_layers(const ReferenceView& view,const CovenantRingRow& rings,OcrModels& models) {
    std::vector<CovenantLayers> result(rings.full_centers.size());
    if(result.empty()) return result;
    auto& general=models.general();
    auto& characters=models.characters();
    models.for_each_read(result.size(),[&](std::size_t index) {
        const double center=rings.full_centers[index];
        const auto x=static_cast<int>(std::lround(center))-name_half_width;
        const auto caption=view.crop({Anchor::Center,Dock::Top,x,name_top,2*name_half_width,name_height});
        const auto name=general.read(caption,0,0,caption.width,caption.height);
        const auto ink=covenant_count_ink(view,center);
        const auto count=ink.pixels==0 ? TextObservation{} :
            characters.read(ink.glyphs,0,0,ink.glyphs.width,ink.glyphs.height);
        result[index]=parse_covenant_layers(center,name,ink,count);
    });
    return result;
}

const char* reason_name(CovenantLayersReason reason) {
    switch(reason) {
    case CovenantLayersReason::CountDigits: return "count_digits";
    case CovenantLayersReason::TemporaryDigits: return "temporary_digits";
    case CovenantLayersReason::UnreadableName: return "unreadable_name";
    case CovenantLayersReason::NoCount: return "no_count";
    case CovenantLayersReason::UnreadableCount: return "unreadable_count";
    }
    return "";
}

std::string covenant_layers_json(const std::vector<CovenantLayers>& layers) {
    const auto number=[](double value) {
        char buffer[32];
        return std::string(buffer,std::to_chars(buffer,buffer+sizeof buffer,value).ptr);
    };
    std::string result="[";
    for(const auto& entry : layers) {
        if(result.size()>1) result+=',';
        result+="{\"center\":"+number(entry.center)+",\"name\":"+quote_json(entry.name)+
            ",\"name_confidence\":"+number(entry.name_confidence)+
            ",\"layers\":"+(entry.layers ? std::to_string(*entry.layers) : "null")+
            (entry.layers_with_temporary ? ",\"layers_with_temporary\":"+std::to_string(*entry.layers_with_temporary) : "")+
            ",\"count_text\":"+quote_json(entry.count_text)+",\"count_confidence\":"+number(entry.count_confidence)+
            ",\"reason\":"+quote_json(reason_name(entry.reason))+"}";
    }
    return result+"]";
}
}
