#include "stronghold/covenant_bar_detection.hpp"
#include "stronghold/covenant_layers.hpp"
#include "stronghold/analysis.hpp"
#include "stronghold/recognition.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <sstream>
namespace stronghold {
namespace {
void expect(bool condition,const std::string& message) {
    if(!condition) throw Error("test_failed",message);
}
CovenantRingRow row(std::vector<double> centers,bool partial_left,bool partial_right) {
    return {std::move(centers),partial_left,partial_right};
}
std::vector<double> lattice(double first,int count) {
    std::vector<double> result;
    for(int i=0;i<count;++i) result.push_back(first+120*i);
    return result;
}
void expect_recognized(const CovenantRingRow& rings,CovenantBarAlignment alignment,double lattice_x,const char* label) {
    const auto observed=classify_covenant_bar(rings);
    expect(observed.reason==CovenantBarReason::Recognized && observed.alignment==alignment &&
           observed.lattice_x && std::abs(*observed.lattice_x-lattice_x)<1e-9 && observed.rings.full_centers==rings.full_centers,
           std::string("Covenant bar classification: ")+label);
}
void expect_empty(const CovenantRingRow& rings,CovenantBarReason reason,const char* label) {
    const auto observed=classify_covenant_bar(rings);
    expect(observed.reason==reason && !observed.alignment,std::string("Covenant bar empty classification: ")+label);
}

void test_classification() {
    expect_recognized(row(lattice(570,7),false,true),CovenantBarAlignment::LeftAligned,570,"left end");
    expect_recognized(row(lattice(572,7),false,true),CovenantBarAlignment::LeftAligned,572,"left end +2");
    expect_recognized(row(lattice(568,7),false,true),CovenantBarAlignment::LeftAligned,568,"left end -2");
    expect_empty(row(lattice(572.5,7),false,true),CovenantBarReason::UnalignedEnd,"left end beyond tolerance");
    expect_empty(row({573,691,811,931,1051,1171,1291},false,true),
                 CovenantBarReason::UnalignedEnd,"measured first ring beyond tolerance");
    expect_recognized(row(lattice(630,7),true,false),CovenantBarAlignment::RightAligned,630,"right end");
    expect_recognized(row(lattice(632,7),true,false),CovenantBarAlignment::RightAligned,632,"right end +2");
    expect_empty(row(lattice(627.5,7),true,false),CovenantBarReason::UnalignedEnd,"right end beyond tolerance");
    expect_empty(row({629,749,869,989,1109,1229,1347},true,false),
                 CovenantBarReason::UnalignedEnd,"measured last ring beyond tolerance");
    expect_recognized(row(lattice(660,6),true,true),CovenantBarAlignment::Between,660,"both sides cut");
    expect_empty(row(lattice(570,7),true,true),CovenantBarReason::PartialRingMismatch,"left partial ring outside the fade");
    expect_empty(row(lattice(630,7),true,true),CovenantBarReason::PartialRingMismatch,"right partial ring outside the fade");
    expect_empty(row(lattice(676,6),true,true),CovenantBarReason::PartialRingMismatch,"left partial ring fully visible");
    expect_empty(row(lattice(640,6),true,true),CovenantBarReason::PartialRingMismatch,"right partial ring fully visible");
    expect_recognized(row({900,1020},false,false),CovenantBarAlignment::Fits,900,"two centered rings");
    expect_recognized(row(lattice(600,7),false,false),CovenantBarAlignment::Fits,600,"seven centered rings");
    expect_recognized(row({901.5,1021.5},false,false),CovenantBarAlignment::Fits,901.5,"centered within tolerance");
    expect_empty(row({870,990},false,false),CovenantBarReason::MissingLatticeRing,"off-center short row");
    expect_empty(row({900,1140},false,false),CovenantBarReason::MissingLatticeRing,"symmetric row with a gap");
    expect_empty(row(lattice(575,7),false,false),CovenantBarReason::UnalignedEnd,"no partial ring, not centered");
    expect_empty(row(lattice(580,7),false,true),CovenantBarReason::UnalignedEnd,"left side unaligned");
    expect_empty(row(lattice(620,7),true,false),CovenantBarReason::UnalignedEnd,"right side unaligned");
    expect_empty(row(lattice(604,6),false,false),CovenantBarReason::MissingLatticeRing,"overshoot past the right end");
    expect_empty(row(lattice(817.8,5),false,true),CovenantBarReason::MissingLatticeRing,"overshoot past the left end");
    expect_empty(row({570,690,930,1050,1170,1290},false,true),CovenantBarReason::MissingLatticeRing,"gap in the row");
    expect_empty(row(lattice(660,6),false,true),CovenantBarReason::MissingLatticeRing,"cut ring on the left without its flag");
    expect_recognized(row(lattice(661.5,6),true,true),CovenantBarAlignment::Between,661.5,"partial slots near the edges");
    expect_empty(row({},false,false),CovenantBarReason::NoRings,"no rings");
    expect_empty(row({},true,true),CovenantBarReason::NoRings,"only partial rings");
    expect_empty(row({570,695},false,true),CovenantBarReason::LatticeMismatch,"pitch off by 5");
    expect_empty(row({570,600},false,true),CovenantBarReason::LatticeMismatch,"two rings in one slot");
    const auto mismatch=classify_covenant_bar(row({570,695},false,true));
    expect(!mismatch.lattice_x && mismatch.rings.full_centers.size()==2,"Lattice mismatch keeps the rings and no lattice");
    expect(CovenantBarObservation{}.reason==CovenantBarReason::ScreenNotSupported,"Default covenant bar is not detected");
    expect(Analysis{}.covenant_bar.reason==CovenantBarReason::ScreenNotSupported,"Analysis starts without covenant bar detection");
    const Frame wide{2560,1080,std::vector<std::uint8_t>(2560*1080*3)};
    expect(observe_covenant_bar(wide).reason==CovenantBarReason::UnsupportedLayout && !observe_covenant_bar(wide).alignment,
           "Wider than 16:9 is an unsupported covenant bar layout");
    std::cout << "recognition: covenant bar classification table and every reason passed\n";
}

Frame synthetic_bar(int width,int height,const std::vector<double>& centers) {
    Frame frame{width,height,std::vector<std::uint8_t>(static_cast<std::size_t>(width)*height*3)};
    const double scale=std::min(width/1920.0,height/1080.0), spare=(width/scale-1920)/2;
    for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
        const double rx=(x+.5)/scale-spare, ry=(y+.5)/scale;
        std::array<std::uint8_t,3> color{40,32,21};
        if(rx>=515 && rx<=1404) for(const double center : centers) {
            const double distance=std::hypot(rx-center,ry-132);
            if(distance<=30) color={45,50,49};
            else if(distance<=33) color={40,60,55};
            else if(distance<=38) color={0,255,195};
            else continue;
            break;
        }
        std::copy(color.begin(),color.end(),frame.rgb.begin()+(static_cast<std::size_t>(y)*width+x)*3);
    }
    return frame;
}
void test_synthetic_detection() {
    const auto check=[](const Frame& frame,const std::vector<double>& full,CovenantBarAlignment alignment,const char* label) {
        const auto observed=observe_covenant_bar(frame);
        bool close=observed.rings.full_centers.size()==full.size();
        for(std::size_t i=0;close && i<full.size();++i) close=std::abs(observed.rings.full_centers[i]-full[i])<=.5;
        expect(close && observed.alignment==alignment,std::string("Synthetic covenant bar detection: ")+label);
    };
    auto left=lattice(570,7);
    auto drawn=left; drawn.push_back(1410);
    check(synthetic_bar(1920,1080,drawn),left,CovenantBarAlignment::LeftAligned,"1920x1080 left end");
    check(synthetic_bar(1440,1080,drawn),left,CovenantBarAlignment::LeftAligned,"1440x1080 left end");
    auto right=lattice(630,7);
    drawn=right; drawn.insert(drawn.begin(),510);
    check(synthetic_bar(2560,1440,drawn),right,CovenantBarAlignment::RightAligned,"2560x1440 right end");
    check(synthetic_bar(1920,1200,{900,1020}),{900,1020},CovenantBarAlignment::Fits,"1920x1200 centered pair");
    const auto none=observe_covenant_bar(synthetic_bar(1440,1080,{}));
    expect(none.reason==CovenantBarReason::NoRings && !none.rings.partial_left && !none.rings.partial_right,
           "Synthetic covenant bar without rings");
    std::cout << "recognition: synthetic covenant bar detection at 16:9, 16:10 and 4:3 passed\n";
}

// docs/swipe-tool.md 「离线验证」 single-frame labels for packages A-F.
enum class Label { LeftAligned, RightAligned, Between, Fits, Empty, BetweenOrEmpty, EmptyScreen };
struct LabelRange { char package; int first, last; Label label; };
constexpr LabelRange labels[]{
    {'B',1,8,Label::LeftAligned},{'C',23,26,Label::LeftAligned},{'D',11,17,Label::LeftAligned},{'D',35,38,Label::LeftAligned},
    {'E',1,5,Label::LeftAligned},{'E',35,36,Label::LeftAligned},{'F',20,24,Label::LeftAligned},{'F',50,53,Label::LeftAligned},
    {'B',16,23,Label::RightAligned},{'C',1,9,Label::RightAligned},{'D',24,26,Label::RightAligned},{'D',50,54,Label::RightAligned},
    {'E',20,23,Label::RightAligned},{'F',34,38,Label::RightAligned},{'F',28,28,Label::RightAligned},{'F',41,41,Label::RightAligned},
    {'B',9,9,Label::Between},{'D',18,18,Label::Between},
    {'A',25,27,Label::Fits},{'A',42,47,Label::Fits},
    {'A',1,8,Label::Empty},{'B',10,15,Label::Empty},{'C',11,22,Label::Empty},{'D',19,23,Label::Empty},{'D',28,34,Label::Empty},
    {'D',40,41,Label::Empty},{'E',9,19,Label::Empty},{'E',28,34,Label::Empty},{'F',29,33,Label::Empty},{'F',43,48,Label::Empty},
    {'C',10,10,Label::BetweenOrEmpty},{'D',27,27,Label::BetweenOrEmpty},{'D',39,39,Label::BetweenOrEmpty},
    {'E',6,8,Label::BetweenOrEmpty},{'E',24,27,Label::BetweenOrEmpty},{'F',25,27,Label::BetweenOrEmpty},
    {'F',39,40,Label::BetweenOrEmpty},{'F',42,42,Label::BetweenOrEmpty},
    {'D',6,7,Label::EmptyScreen},{'F',17,19,Label::EmptyScreen},
};
const std::map<char,std::wstring> package_ids{
    {'A',L"0dd21601997e"},{'B',L"65800d6cea37"},{'C',L"d5011d7abf66"},
    {'D',L"2475f63fa267"},{'E',L"7fd29d4cf742"},{'F',L"a80d82953f4b"},
};
std::string describe(const CovenantBarObservation& observed) {
    std::ostringstream text;
    text << (observed.alignment ? name(*observed.alignment) : "empty") << '/' << reason_name(observed.reason)
         << " partial " << observed.rings.partial_left << observed.rings.partial_right << " centers";
    for(const double center : observed.rings.full_centers) text << ' ' << center;
    return text.str();
}
bool matches(Label label,const CovenantBarObservation& observed) {
    switch(label) {
    case Label::LeftAligned: return observed.alignment==CovenantBarAlignment::LeftAligned;
    case Label::RightAligned: return observed.alignment==CovenantBarAlignment::RightAligned;
    case Label::Between: return observed.alignment==CovenantBarAlignment::Between;
    case Label::Fits: return observed.alignment==CovenantBarAlignment::Fits;
    case Label::Empty: case Label::EmptyScreen: return !observed.alignment;
    case Label::BetweenOrEmpty: return !observed.alignment || observed.alignment==CovenantBarAlignment::Between;
    }
    return false;
}
void test_development_labels() {
    wchar_t root[32768]{}, maa[32768]{};
    if(!GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_COVENANT_PACKAGES",root,32768)) return;
    std::map<char,fs::path> packages;
    for(const auto& entry : fs::directory_iterator(fs::path(root))) for(const auto& [package,id] : package_ids) {
        const auto directory=entry.path().filename().wstring();
        if(directory.size()>id.size() && directory.ends_with(L"-"+id)) packages[package]=entry.path();
    }
    expect(packages.size()==package_ids.size(),"Covenant development packages A-F are not all present");
    std::optional<OcrModels> models;
    if(GetEnvironmentVariableW(L"STRONGHOLD_MAA_ROOT",maa,32768)) models.emplace(fs::path(maa));
    std::map<char,std::pair<int,int>> counts;
    std::vector<std::string> failures;
    int skipped=0;
    for(const auto& range : labels) for(int index=range.first;index<=range.last;++index) {
        if(range.label==Label::EmptyScreen && !models) { ++skipped; continue; }
        auto frame=load_arkocr_frame(packages.at(range.package),index);
        // F 20 is rest before the shop opens; B 1 is a plain ordinary screen.
        const bool ordinary_probe=(range.package=='B' && index==1) || (range.package=='F' && index==20);
        CovenantBarObservation observed;
        if(models && (range.label==Label::EmptyScreen || ordinary_probe)) {
            const auto analysis=analyze_capture(std::move(frame),*models);
            if(ordinary_probe) expect(analysis.category=="ordinary_in_game",std::string("Covenant bar ")+range.package+' '+std::to_string(index)+" must be an ordinary screen");
            observed=analysis.covenant_bar;
        } else {
            observed=observe_covenant_bar(frame.capture.frame);
        }
        auto& [passed,total]=counts[range.package];
        ++total;
        if(matches(range.label,observed)) ++passed;
        else failures.push_back(std::string(1,range.package)+' '+std::to_string(index)+": "+describe(observed));
    }
    for(const auto& [package,count] : counts)
        std::cout << "recognition: covenant bar labels " << package << ' ' << count.first << '/' << count.second << '\n';
    if(skipped) std::cout << "recognition: covenant bar transition frames skipped without STRONGHOLD_MAA_ROOT: " << skipped << '\n';
    std::string message="Covenant bar development labels failed:";
    for(const auto& failure : failures) message+="\n  "+failure;
    expect(failures.empty(),message);
    std::cout << "recognition: covenant bar development package labels passed\n";
}
}
namespace {
void test_layers() {
    const auto parse=[](const TextObservation& name,const CovenantCountInk& ink,const TextObservation& count) {
        return parse_covenant_layers(570,name,ink,count);
    };
    const TextObservation name{"奥术",.95};
    const CovenantCountInk two{{},80,false,0,2,false};
    const CovenantCountInk orange_three{{},180,true,0,3,false};
    const auto expect_layers=[&](const CovenantLayers& result,std::optional<int> layers,CovenantLayersReason reason,const char* label,
                                 std::optional<int> with_temporary={}) {
        expect(result.layers==layers && result.layers_with_temporary==with_temporary && result.reason==reason && result.center==570,
               std::string("Covenant layers: ")+label);
    };
    using Reason=CovenantLayersReason;
    expect_layers(parse(name,two,{"35",.95}),35,Reason::CountDigits,"two digits");
    expect_layers(parse(name,{{},80,false,0,1,false},{"0",.95}),0,Reason::CountDigits,"zero is a count");
    expect_layers(parse(name,{{},200,false,0,3,false},{"264",.95}),264,Reason::CountDigits,"three digits");
    expect_layers(parse({"奥术",.949},two,{"35",.99}),{},Reason::UnreadableName,"a count without a sure name");
    expect_layers(parse({"V奥术",.99},two,{"35",.99}),{},Reason::UnreadableName,"a letter in the name");
    expect_layers(parse({"奥术，",.99},two,{"35",.99}),{},Reason::UnreadableName,"punctuation in the name");
    expect_layers(parse(name,{},{}),{},Reason::NoCount,"no number is not zero");
    expect_layers(parse(name,orange_three,{"175",.99}),{},Reason::TemporaryDigits,"an orange number is not a permanent count",175);
    expect_layers(parse(name,orange_three,{"17",.99}),{},Reason::UnreadableCount,"an orange number that dropped a digit");
    expect_layers(parse(name,orange_three,{"175",.949}),{},Reason::UnreadableCount,"an unsure orange number");
    expect_layers(parse(name,{{},180,true,10,3,false},{"175",.99}),{},Reason::UnreadableCount,"an orange number with white ink");
    expect_layers(parse(name,{{},80,false,10,2,false},{"35",.99}),{},Reason::UnreadableCount,"a white number with orange ink");
    expect_layers(parse(name,{{},0,false,10,0,false},{}),{},Reason::UnreadableCount,"stray orange ink is not a missing number");
    expect_layers(parse(name,two,{"35",.949}),{},Reason::UnreadableCount,"low confidence");
    expect_layers(parse(name,two,{"3",.99}),{},Reason::UnreadableCount,"a dropped digit");
    expect_layers(parse(name,two,{"3A",.99}),{},Reason::UnreadableCount,"a letter");
    expect_layers(parse(name,two,{"05",.99}),{},Reason::UnreadableCount,"a leading zero");
    expect_layers(parse(name,{{},80,false,0,2,true},{"35",.99}),{},Reason::UnreadableCount,"ink cut off at the edge");
    expect_layers(parse(name,{{},80,false,0,2,false,1.5},{"35",.99}),35,Reason::CountDigits,"a centered number");
    expect_layers(parse(name,{{},80,false,0,2,false,3},{"35",.99}),{},Reason::UnreadableCount,"a number that lost its first digit");

    // Two light strokes over a cyan ring, one gray stroke pixel, then orange strokes.
    Frame frame{1920,1200,std::vector<std::uint8_t>(1920*1200*3)};
    const auto fill=[&](int x,int y,int width,int height,std::array<std::uint8_t,3> color) {
        for(int row=y;row<y+height;++row) for(int column=x;column<x+width;++column)
            std::copy(color.begin(),color.end(),frame.rgb.begin()+(static_cast<std::ptrdiff_t>(row)*1920+column)*3);
    };
    fill(540,150,60,18,{0,220,170});
    fill(558,152,3,12,{255,255,255});
    fill(572,152,3,12,{182,182,182});
    fill(580,152,3,12,{120,118,116});
    const auto ink=covenant_count_ink(ReferenceView(frame),570.2);
    expect(ink.pixels==72 && ink.glyph_runs==2 && !ink.temporary && ink.other_pixels==0 && !ink.touches_edge,
           "Covenant count ink isolation");
    expect(std::abs(ink.offset-(-3.7))<1e-9,"Covenant count ink offset");
    expect(covenant_count_ink(ReferenceView(frame),566.5).offset==0,"Covenant count ink is centered");
    fill(584,152,3,12,{200,176,160});
    expect(covenant_count_ink(ReferenceView(frame),570.2).other_pixels==36,"Covenant pale orange ink");
    fill(584,152,3,12,{0,0,0});
    fill(572,149,3,3,{182,182,182});
    expect(covenant_count_ink(ReferenceView(frame),570.2).touches_edge,"Covenant ink at the top edge");
    fill(572,149,3,3,{0,220,170});
    // The same strokes in the measured orange: the glyphs come from the orange ink alone.
    fill(558,152,3,12,{205,200,22});
    fill(572,152,3,12,{220,195,10});
    const auto orange=covenant_count_ink(ReferenceView(frame),570.2);
    expect(orange.temporary && orange.pixels==72 && orange.glyph_runs==2 && orange.other_pixels==0,"Covenant orange ink isolation");
    fill(584,152,3,12,{255,255,255});
    expect(covenant_count_ink(ReferenceView(frame),570.2).other_pixels==36,"Covenant white ink beside an orange number");
    std::cout << "recognition: covenant layers parsing and number ink passed\n";
}
}
void run_covenant_bar_tests() {
    test_layers();
    test_classification();
    test_synthetic_detection();
    test_development_labels();
}
}
