#include "stronghold/damage_share.hpp"
#include "stronghold/observation.hpp"
#include <algorithm>
#include <charconv>
namespace stronghold {
namespace {
// 1920x1200 reference pixels, docked right and to the vertical middle: on 1920x1200 the panel sits 60 px lower
// than on 16:9, where the two docks coincide. Rows repeat every 118 px; each percent line is centred near x 1741
// and its name line, above the crop, is never read.
constexpr int row_left=1680, row_width=118, first_row_top=456, row_pitch=118, row_height=26, max_rows=3;
constexpr Region toggle_region{Anchor::Right,Dock::Middle,1802,344,54,30};
// Measured on 2560x1440: the icon is 16-18 px wide with gaps of at most 1 px inside it and 5 px or more after it;
// digits are 7-17 px and the percent sign 23-24 px.
constexpr int icon_gap=2, min_icon_width=12, max_icon_width=22, max_digit_width=18, min_percent_width=19;
constexpr int max_percent=100;

bool white(const std::uint8_t* pixel) {
    const auto [low,high]=std::minmax({pixel[0],pixel[1],pixel[2]});
    return low>=200 && high-low<=40;
}
}

DamageShareColumns split_damage_share_columns(const std::vector<bool>& ink_columns) {
    struct Run { int first, last; int width() const { return last-first+1; } };
    std::vector<Run> runs;
    for(int column=0;column<static_cast<int>(ink_columns.size());++column) {
        if(!ink_columns[static_cast<std::size_t>(column)]) continue;
        if(!runs.empty() && runs.back().last==column-1) runs.back().last=column;
        else runs.push_back({column,column});
    }
    DamageShareColumns result;
    if(runs.empty()) return result;
    Run icon=runs.front();
    std::size_t next=1;
    for(;next<runs.size() && runs[next].first-icon.last-1<=icon_gap;++next) icon.last=runs[next].last;
    if(icon.width()<min_icon_width || icon.width()>max_icon_width || runs.size()-next<2) return result;
    const Run percent=runs.back();
    const std::size_t digits=runs.size()-1-next;
    if(percent.width()<min_percent_width || digits>3) return result;
    for(std::size_t run=next;run+1<runs.size();++run) if(runs[run].width()>max_digit_width) return result;
    result={true,runs[next].first,runs[runs.size()-2].last,digits};
    return result;
}

DamageShareInk damage_share_ink(const ReferenceView& view,int row) {
    const auto crop=view.crop({Anchor::Right,Dock::Middle,row_left,first_row_top+row*row_pitch,row_width,row_height});
    DamageShareInk ink;
    std::vector<int> column_pixels(static_cast<std::size_t>(crop.width));
    for(int y=0;y<crop.height;++y) for(int x=0;x<crop.width;++x)
        if(white(crop.rgb.data()+(static_cast<std::size_t>(y)*crop.width+x)*3)) {
            ++ink.pixels;
            ++column_pixels[static_cast<std::size_t>(x)];
        }
    std::vector<bool> columns(column_pixels.size());
    // A lone white pixel is compression noise, not a stroke.
    std::transform(column_pixels.begin(),column_pixels.end(),columns.begin(),[](int pixels) { return pixels>=2; });
    ink.columns=split_damage_share_columns(columns);
    if(!ink.columns.laid_out) return ink;
    constexpr int margin=4;
    const int first=ink.columns.first_digit_column, last=ink.columns.last_digit_column;
    ink.digits={last-first+1+2*margin,crop.height,{}};
    ink.digits.rgb.resize(static_cast<std::size_t>(ink.digits.width)*ink.digits.height*3);
    for(int y=0;y<crop.height;++y) for(int x=first;x<=last;++x)
        if(white(crop.rgb.data()+(static_cast<std::size_t>(y)*crop.width+x)*3))
            std::fill_n(ink.digits.rgb.data()+(static_cast<std::size_t>(y)*ink.digits.width+x-first+margin)*3,3,std::uint8_t{255});
    return ink;
}

DamageShare parse_damage_share(const DamageShareInk& ink,const TextObservation& digits) {
    DamageShare result{{},digits.text,digits.confidence};
    int value=0;
    const auto* end=digits.text.data()+digits.text.size();
    const auto parsed=std::from_chars(digits.text.data(),end,value);
    if(ink.columns.laid_out && digits.confidence>=.95 && digits.text.size()==ink.columns.digit_runs &&
       parsed.ec==std::errc{} && parsed.ptr==end && value>=0 && value<=max_percent && std::to_string(value)==digits.text) {
        result.percent=value;
        result.reason=DamageShareReason::PercentDigits;
    }
    return result;
}

std::vector<DamageShare> read_damage_share(const ReferenceView& view,OcrModels& models) {
    const auto toggle_crop=view.crop(toggle_region);
    const auto toggle=models.general().read(toggle_crop,0,0,toggle_crop.width,toggle_crop.height);
    std::vector<DamageShare> rows;
    if(toggle.text!="隐藏" || toggle.confidence<.9) return rows;
    for(int row=0;row<max_rows;++row) {
        const auto ink=damage_share_ink(view,row);
        if(ink.pixels==0) break;
        const auto digits=ink.columns.laid_out ?
            models.characters().read(ink.digits,0,0,ink.digits.width,ink.digits.height) : TextObservation{};
        rows.push_back(parse_damage_share(ink,digits));
    }
    return rows;
}

const char* reason_name(DamageShareReason reason) {
    switch(reason) {
    case DamageShareReason::PercentDigits: return "percent_digits";
    case DamageShareReason::UnreadablePercent: return "unreadable_percent";
    }
    return "";
}

std::string damage_share_json(const std::vector<DamageShare>& rows) {
    std::string result="[";
    for(const auto& row : rows) {
        if(result.size()>1) result+=',';
        char confidence[32];
        result+="{\"percent\":"+(row.percent ? std::to_string(*row.percent) : std::string("null"))+
            ",\"text\":"+quote_json(row.text)+
            ",\"confidence\":"+std::string(confidence,std::to_chars(confidence,confidence+sizeof confidence,row.confidence).ptr)+
            ",\"reason\":"+quote_json(reason_name(row.reason))+"}";
    }
    return result+"]";
}
}
