#include "stronghold/covenant_bar_detection.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <numbers>
namespace stronghold {
namespace {
// docs/swipe-tool.md 「实测几何」 in 1920x1080 reference pixels. The bar is center-anchored
// and top-docked, so these coincide with ReferenceView's 1920x1200 grid.
constexpr double pitch=120, first_slot=570, last_slot=1350, symmetry_axis=960, tolerance=2;
constexpr double visible_left=510, visible_right=1410;
constexpr double half_intensity_left=515, half_intensity_right=1404, ring_radius=38;
constexpr double whole_left=half_intensity_left+ring_radius, whole_right=half_intensity_right-ring_radius;

constexpr Region bar{Anchor::Center,Dock::Top,420,84,1080,96};
constexpr int row_y=132, first_candidate=470, last_candidate=1450, suppression=30;
// Per sampled angle: the stroke (radii 35-37, outer edge near 38) must outshine both the
// dark gap inside it (radius 31) and the background outside (radius 42). Stroke colors are
// cyan or light gray; the gap and the map are darker in every reviewed frame.
constexpr int stroke_minimum=100, contrast_minimum=25, inner_radius=31, outer_radius=42;
constexpr double sample_left=519, sample_right=1401;
// Calibrated on packages A-F: true rings pass at least 0.61 of their counted angles,
// off-ring positions at most 0.54. A partial ring needs a third of the circle in view, so
// slivers far into a fade band are not reported.
constexpr int pass_numerator=3, pass_denominator=5, minimum_counted=16;

struct Direction { double cos, sin; };
constexpr int angle_count=48;
const auto directions=[] {
    std::array<Direction,angle_count> result{};
    for(int i=0;i<angle_count;++i) {
        const double angle=2*std::numbers::pi*i/angle_count;
        result[i]={std::cos(angle),std::sin(angle)};
    }
    return result;
}();

class Brightness {
public:
    explicit Brightness(const Frame& crop) : width(crop.width), values(static_cast<std::size_t>(crop.width)*crop.height) {
        for(std::size_t i=0;i<values.size();++i)
            values[i]=std::max({crop.rgb[i*3],crop.rgb[i*3+1],crop.rgb[i*3+2]});
    }
    int nearest(double x,double y) const {
        return at(static_cast<int>(std::floor(x+.5)),static_cast<int>(std::floor(y+.5)));
    }
    double bilinear(double x,double y) const {
        const int x0=static_cast<int>(std::floor(x)), y0=static_cast<int>(std::floor(y));
        const double fx=x-x0, fy=y-y0;
        const double top=at(x0,y0)*(1-fx)+at(x0+1,y0)*fx;
        const double bottom=at(x0,y0+1)*(1-fx)+at(x0+1,y0+1)*fx;
        return top*(1-fy)+bottom*fy;
    }
private:
    int at(int x,int y) const { return values[static_cast<std::size_t>(y-bar.y)*width+(x-bar.x)]; }
    int width;
    std::vector<int> values;
};

bool counted(int center,const Direction& d) {
    const double x=center+36*d.cos;
    return x>=sample_left && x<=sample_right;
}
int stroke_contrast(const Brightness& image,int center,const Direction& d) {
    const auto at=[&](int radius) { return image.nearest(center+radius*d.cos,row_y+radius*d.sin); };
    const int stroke=std::max({at(35),at(36),at(37)});
    const int contrast=std::min(stroke-at(inner_radius),stroke-at(outer_radius));
    return stroke>=stroke_minimum && contrast>=contrast_minimum ? contrast : 0;
}

struct Score { int counted=0, passed=0, contrast=0; };
Score score(const Brightness& image,int center) {
    Score result;
    for(const auto& d : directions) {
        if(!counted(center,d)) continue;
        ++result.counted;
        if(const int contrast=stroke_contrast(image,center,d)) { ++result.passed; result.contrast+=contrast; }
    }
    return result;
}
bool better(const Score& a,const Score& b) {
    const auto lhs=std::int64_t{a.passed}*b.counted, rhs=std::int64_t{b.passed}*a.counted;
    return lhs!=rhs ? lhs>rhs : a.contrast>b.contrast;
}

double refine(const Brightness& image,int center) {
    constexpr int steps=44, stroke_steps=20;
    double normal[3][3]{}, right[3]{};
    int rows=0;
    for(const auto& d : directions) {
        if(!counted(center,d) || !stroke_contrast(image,center,d)) continue;
        std::array<double,steps+1> profile{};
        for(int k=0;k<=steps;++k) {
            const double radius=33+k/4.0;
            profile[k]=image.bilinear(center+radius*d.cos,row_y+radius*d.sin);
        }
        const auto peak=static_cast<int>(std::max_element(profile.begin(),profile.begin()+stroke_steps+1)-profile.begin());
        const double half=(profile[peak]+profile[steps])/2;
        double edge=-1;
        for(int k=peak;k<steps;++k) if(profile[k]>=half && half>profile[k+1]) {
            edge=33+(k+(profile[k]-half)/(profile[k]-profile[k+1]))/4;
            break;
        }
        if(edge<0) continue;
        const double row[3]{1,d.cos,d.sin};
        for(int i=0;i<3;++i) {
            right[i]+=row[i]*edge;
            for(int j=0;j<3;++j) normal[i][j]+=row[i]*row[j];
        }
        ++rows;
    }
    const auto determinant=[](const double m[3][3]) {
        return m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1])-m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])+
            m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
    };
    const double full=determinant(normal);
    if(rows<3 || std::abs(full)<1e-6) return center;
    double replaced[3][3];
    for(int i=0;i<3;++i) for(int j=0;j<3;++j) replaced[i][j]=j==1 ? right[i] : normal[i][j];
    return center+determinant(replaced)/full;
}
}

CovenantRingRow detect_covenant_rings(const ReferenceView& view) {
    const Brightness image(view.crop(bar));
    std::vector<Score> scores;
    for(int center=first_candidate;center<=last_candidate;++center) scores.push_back(score(image,center));
    const auto index=[](int center) { return static_cast<std::size_t>(center-first_candidate); };
    CovenantRingRow result;
    for(int center=first_candidate;center<=last_candidate;++center) {
        const auto& candidate=scores[index(center)];
        if(candidate.counted<minimum_counted || candidate.passed*pass_denominator<candidate.counted*pass_numerator) continue;
        bool peak=true;
        for(int other=std::max(first_candidate,center-suppression);peak && other<=std::min(last_candidate,center+suppression);++other) {
            const auto& neighbour=scores[index(other)];
            if(other==center || neighbour.counted<minimum_counted) continue;
            peak=other<center ? better(candidate,neighbour) : !better(neighbour,candidate);
        }
        if(!peak) continue;
        if(center<whole_left) result.partial_left=true;
        else if(center>whole_right) result.partial_right=true;
        else result.full_centers.push_back(refine(image,center)+.5);
    }
    return result;
}

CovenantBarObservation classify_covenant_bar(const CovenantRingRow& rings) {
    CovenantBarObservation result;
    result.rings=rings;
    const auto& centers=rings.full_centers;
    if(centers.empty()) { result.reason=CovenantBarReason::NoRings; return result; }
    std::vector<long> slots;
    double sum=0;
    for(const double center : centers) {
        slots.push_back(std::lround((center-centers.front())/pitch));
        sum+=center-slots.back()*pitch;
    }
    const double lattice=sum/static_cast<double>(centers.size());
    for(std::size_t i=0;i<centers.size();++i)
        if((i>0 && slots[i]<=slots[i-1]) || std::abs(centers[i]-lattice-slots[i]*pitch)>tolerance) {
            result.reason=CovenantBarReason::LatticeMismatch;
            return result;
        }
    result.lattice_x=lattice;
    const double last=lattice+slots.back()*pitch;
    const double left_partial=lattice-pitch, right_partial=last+pitch;
    if((rings.partial_left && (left_partial+ring_radius<=half_intensity_left-tolerance || left_partial>=whole_left+tolerance)) ||
       (rings.partial_right && (right_partial-ring_radius>=half_intensity_right+tolerance || right_partial<=whole_right-tolerance))) {
        result.reason=CovenantBarReason::PartialRingMismatch;
        return result;
    }
    const auto recognized=[&](CovenantBarAlignment alignment) {
        result.alignment=alignment;
        result.reason=CovenantBarReason::Recognized;
        return result;
    };
    // Fits first: lattice slots beyond a centered short row would read as missing rings.
    const bool contiguous=slots.back()==static_cast<long>(slots.size())-1;
    if(!rings.partial_left && !rings.partial_right && contiguous && std::abs((lattice+last)/2-symmetry_axis)<=tolerance)
        return recognized(CovenantBarAlignment::Fits);
    for(auto slot=static_cast<long>(std::ceil((visible_left-lattice)/pitch));lattice+slot*pitch<=visible_right;++slot) {
        if(std::binary_search(slots.begin(),slots.end(),slot) ||
           (rings.partial_left && slot==-1) || (rings.partial_right && slot==slots.back()+1)) continue;
        result.reason=CovenantBarReason::MissingLatticeRing;
        return result;
    }
    if(rings.partial_left && rings.partial_right) return recognized(CovenantBarAlignment::Between);
    if(rings.partial_right && std::abs(centers.front()-first_slot)<=tolerance) return recognized(CovenantBarAlignment::LeftAligned);
    if(rings.partial_left && std::abs(centers.back()-last_slot)<=tolerance) return recognized(CovenantBarAlignment::RightAligned);
    result.reason=CovenantBarReason::UnalignedEnd;
    return result;
}

CovenantBarObservation observe_covenant_bar(const Frame& frame) {
    if(std::int64_t{frame.width}*1080>std::int64_t{frame.height}*1920) {
        CovenantBarObservation result;
        result.reason=CovenantBarReason::UnsupportedLayout;
        return result;
    }
    return classify_covenant_bar(detect_covenant_rings(ReferenceView(frame)));
}

std::string covenant_bar_json(const CovenantBarObservation& observation) {
    const auto number=[](double value) {
        char buffer[32];
        const auto written=std::to_chars(buffer,buffer+sizeof buffer,value);
        return std::string(buffer,written.ptr);
    };
    std::string result="{\"alignment\":";
    result+=observation.alignment ? quote_json(name(*observation.alignment)) : "null";
    result+=",\"reason\":"+quote_json(reason_name(observation.reason))+",\"lattice_x\":";
    result+=observation.lattice_x ? number(*observation.lattice_x) : "null";
    result+=",\"rings\":{\"full_centers\":[";
    for(std::size_t i=0;i<observation.rings.full_centers.size();++i) {
        if(i) result+=',';
        result+=number(observation.rings.full_centers[i]);
    }
    const auto flag=[](bool value) { return value ? "true" : "false"; };
    result+=std::string("],\"partial_left\":")+flag(observation.rings.partial_left)+
        ",\"partial_right\":"+flag(observation.rings.partial_right)+"}}";
    return result;
}
}
