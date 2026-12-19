#include "stronghold/damage_share.hpp"
#include "stronghold/observation.hpp"
#include <array>
#include <initializer_list>
#include <iostream>
#include <utility>
namespace stronghold {
namespace {
void expect(bool condition,const std::string& message) {
    if(!condition) throw Error("test_failed",message);
}

std::vector<bool> columns(std::initializer_list<std::pair<int,int>> runs) {
    std::vector<bool> result(118);
    for(const auto& [first,last] : runs) for(int column=first;column<=last;++column) result[static_cast<std::size_t>(column)]=true;
    return result;
}

void test_columns() {
    // Runs measured on 2560x1440 frames, shifted to the row crop: icon, digits, percent sign.
    const auto eighteen=split_damage_share_columns(columns({{23,24},{26,38},{46,52},{58,70},{76,99}}));
    expect(eighteen.laid_out && eighteen.digit_runs==2 && eighteen.first_digit_column==46 && eighteen.last_digit_column==70,
        "Damage share columns: 18%");
    const auto zero=split_damage_share_columns(columns({{28,28},{30,43},{50,66},{72,94}}));
    expect(zero.laid_out && zero.digit_runs==1 && zero.first_digit_column==50,"Damage share columns: 0%");
    expect(split_damage_share_columns(columns({{20,37},{44,50},{56,62},{68,80},{86,109}})).digit_runs==3,
        "Damage share columns: 100%");
    expect(!split_damage_share_columns(columns({})).laid_out,"Damage share columns: no ink");
    expect(!split_damage_share_columns(columns({{20,37},{76,99}})).laid_out,"Damage share columns: no digits");
    expect(!split_damage_share_columns(columns({{20,37},{46,52},{58,70}})).laid_out,"Damage share columns: no percent sign");
    expect(!split_damage_share_columns(columns({{20,60},{66,72},{78,101}})).laid_out,"Damage share columns: an icon too wide");
    expect(!split_damage_share_columns(columns({{20,37},{44,64},{70,93}})).laid_out,"Damage share columns: a digit too wide");
    expect(!split_damage_share_columns(columns({{0,17},{22,28},{32,38},{42,48},{52,58},{64,87}})).laid_out,
        "Damage share columns: four digits");
}

void test_parse() {
    DamageShareInk two;
    two.columns={true,46,70,2};
    const auto expect_share=[](const DamageShare& row,std::optional<int> percent,DamageShareReason reason,const char* label) {
        expect(row.percent==percent && row.reason==reason,std::string("Damage share: ")+label);
    };
    using Reason=DamageShareReason;
    expect_share(parse_damage_share(two,{"18",.95}),18,Reason::PercentDigits,"two digits");
    DamageShareInk one=two;
    one.columns.digit_runs=1;
    expect_share(parse_damage_share(one,{"0",.99}),0,Reason::PercentDigits,"zero is a share");
    DamageShareInk three=two;
    three.columns.digit_runs=3;
    expect_share(parse_damage_share(three,{"100",.99}),100,Reason::PercentDigits,"the whole fight");
    expect_share(parse_damage_share(three,{"101",.99}),{},Reason::UnreadablePercent,"over 100");
    expect_share(parse_damage_share(two,{"18",.949}),{},Reason::UnreadablePercent,"low confidence");
    expect_share(parse_damage_share(two,{"1",.99}),{},Reason::UnreadablePercent,"merged ones");
    expect_share(parse_damage_share(two,{"08",.99}),{},Reason::UnreadablePercent,"a leading zero");
    expect_share(parse_damage_share(two,{"1%",.99}),{},Reason::UnreadablePercent,"a percent sign");
    DamageShareInk scattered=two;
    scattered.columns.laid_out=false;
    expect_share(parse_damage_share(scattered,{"18",.99}),{},Reason::UnreadablePercent,"ink in no known layout");
}

void test_ink() {
    // One row on a 1920x1200 frame, where reference and source pixels coincide: a white icon, two white digits with
    // a red damage number over them, a white percent sign and green name text above.
    Frame frame{1920,1200,std::vector<std::uint8_t>(1920*1200*3)};
    const auto fill=[&](int x,int y,int width,int height,std::array<std::uint8_t,3> color) {
        for(int row=y;row<y+height;++row) for(int column=x;column<x+width;++column)
            std::copy(color.begin(),color.end(),frame.rgb.begin()+(static_cast<std::ptrdiff_t>(row)*1920+column)*3);
    };
    const int top=456+118;
    fill(1703,top-30,80,20,{80,230,170});
    fill(1703,top+6,16,14,{255,255,255});
    fill(1726,top+4,7,19,{240,240,240});
    fill(1738,top+4,13,19,{250,250,250});
    fill(1720,top+8,40,10,{230,40,30});
    fill(1756,top+4,24,19,{255,255,255});
    const auto ink=damage_share_ink(ReferenceView(frame),1);
    expect(ink.columns.laid_out && ink.columns.digit_runs==2,"Damage share ink layout");
    expect(ink.digits.width==25+8 && ink.digits.height==26,"Damage share digit crop");
    const auto lit=[&](int x,int y) { return ink.digits.rgb[(static_cast<std::size_t>(y)*ink.digits.width+x)*3]==255; };
    expect(lit(4,4) && !lit(4,10) && lit(16,20) && !lit(12,20) && !lit(0,4),"Damage share digit ink keeps only white digits");
    expect(damage_share_ink(ReferenceView(frame),2).pixels==0,"Damage share empty row");
}
}

void run_damage_share_tests() {
    test_columns();
    test_parse();
    test_ink();
    std::cout << "recognition: damage share columns, parsing and ink isolation passed\n";
}
}
