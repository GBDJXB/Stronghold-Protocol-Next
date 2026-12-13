#include "stronghold/recognition.hpp"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <regex>

namespace stronghold {
namespace {
using namespace winrt::Windows::Data::Json;
using Microsoft::WRL::ComPtr;
constexpr std::uintmax_t metadata_limit = 1024 * 1024;
constexpr std::uintmax_t image_limit = 128 * 1024 * 1024;
constexpr int dimension_limit = 16384;
constexpr std::uint64_t pixel_limit = 32 * 1024 * 1024;
[[noreturn]] void invalid(const char* field) { throw Error("archive_metadata_invalid", std::string("Invalid or missing metadata field: ") + field); }
IJsonValue member(const JsonObject& object, const char* key, JsonValueType type, bool nullable = false) {
    const auto name = winrt::to_hstring(key);
    if (!object.HasKey(name)) invalid(key);
    auto value = object.GetNamedValue(name);
    if (value.ValueType() != type && !(nullable && value.ValueType() == JsonValueType::Null)) invalid(key);
    return value;
}
JsonObject object(const JsonObject& o, const char* key) { return member(o,key,JsonValueType::Object).GetObject(); }
std::string text(const JsonObject& o, const char* key, bool nullable = false) {
    auto v = member(o,key,JsonValueType::String,nullable);
    return v.ValueType() == JsonValueType::Null ? "" : winrt::to_string(v.GetString());
}
bool matches_text(const JsonObject& o,const wchar_t* key,const wchar_t* expected) {
    if(!o.HasKey(key)) return false;
    const auto v=o.GetNamedValue(key);
    return v.ValueType()==JsonValueType::String && v.GetString()==expected;
}
bool boolean(const JsonObject& o, const char* key) { return member(o,key,JsonValueType::Boolean).GetBoolean(); }
double number(const JsonObject& o, const char* key, bool nullable = false) {
    auto v = member(o,key,JsonValueType::Number,nullable);
    if (v.ValueType() == JsonValueType::Null) return 0;
    auto n = v.GetNumber();
    if (!std::isfinite(n)) invalid(key);
    return n;
}
std::int64_t integer(const JsonObject& o, const char* key, double low, double high, bool nullable = false) {
    const double n = number(o,key,nullable);
    if (std::trunc(n) != n || n < low || n > high) invalid(key);
    return static_cast<std::int64_t>(n);
}
std::uint64_t decimal(const JsonObject& o, const char* key, bool nullable = false) {
    const auto s = text(o,key,nullable);
    if (s.empty() && nullable && member(o,key,JsonValueType::String,true).ValueType() == JsonValueType::Null) return 0;
    std::uint64_t n = 0;
    auto result = std::from_chars(s.data(),s.data()+s.size(),n);
    if (s.empty() || result.ec != std::errc{} || result.ptr != s.data()+s.size() || s.front() == '+') invalid(key);
    return n;
}
void timestamp(const std::string& s) {
    if(s.size()!=24 || s[4]!='-' || s[7]!='-' || s[10]!='T' || s[13]!=':' || s[16]!=':' || s[19]!='.' || s[23]!='Z') invalid("request timestamp");
    for(std::size_t i=0;i<s.size();++i)
        if(i!=4 && i!=7 && i!=10 && i!=13 && i!=16 && i!=19 && i!=23 && (s[i]<'0' || s[i]>'9')) invalid("request timestamp");
    auto n=[&](std::size_t pos,std::size_t size){ return std::stoi(s.substr(pos,size)); };
    const std::chrono::year_month_day date{std::chrono::year{n(0,4)},std::chrono::month{static_cast<unsigned>(n(5,2))},std::chrono::day{static_cast<unsigned>(n(8,2))}};
    if(!date.ok() || n(0,4)<1 || n(11,2)>23 || n(14,2)>59 || n(17,2)>59) invalid("request timestamp");
}
void nonnegative(const JsonObject& o, const char* key, bool nullable = false) { if(number(o,key,nullable) < 0) invalid(key); }
void strings(const JsonObject& o, const char* key, std::vector<std::string>& out) {
    for (const auto& v : member(o,key,JsonValueType::Array).GetArray()) {
        if(v.ValueType() != JsonValueType::String) invalid(key);
        out.push_back(winrt::to_string(v.GetString()));
    }
}
void require_file(const fs::path& path, std::uintmax_t limit, const char* missing) {
    std::error_code ec;
    const auto status = fs::symlink_status(path,ec);
    if(ec || !fs::exists(status)) throw Error(missing,"Required archive file is missing or inaccessible");
    if(!fs::is_regular_file(status) || (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
        throw Error("archive_path", "Archive files must be regular files without reparse points");
    const auto bytes = fs::file_size(path,ec);
    if(ec) throw Error("archive_io", "Cannot determine archive file size");
    if(bytes > limit) throw Error("archive_resource_limit", "Archive file exceeds size limit");
}
std::string read_metadata(const fs::path& path) {
    require_file(path,metadata_limit,"archive_metadata_missing");
    std::ifstream input(path,std::ios::binary);
    std::string bytes(metadata_limit+1,'\0');
    input.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(input.gcount()));
    if(bytes.size()>metadata_limit) throw Error("archive_resource_limit","Metadata exceeds size limit");
    if(input.bad() || (!input.eof() && input.fail())) throw Error("archive_io","Cannot read "+path.filename().string());
    return bytes;
}
JsonObject parse_metadata(const std::string& bytes,const std::string& name) {
    try { return JsonObject::Parse(winrt::hstring(wide(bytes))); }
    catch(const winrt::hresult_error&) { throw Error("archive_metadata_invalid",name+" is not a JSON object"); }
    catch(const Error& e) { if(e.code == "utf8") throw Error("archive_metadata_invalid",name+" is not UTF-8"); throw; }
}
std::string one_line_json(const std::string& bytes) {
    constexpr auto whitespace = " \t\r\n\v\f";
    const auto first = bytes.find_first_not_of(whitespace), last = bytes.find_last_not_of(whitespace);
    auto line = bytes.substr(first,last-first+1);
    std::replace_if(line.begin(),line.end(),[](char c){ return c=='\r' || c=='\n'; },' ');
    return line;
}
void hr(HRESULT result,const char* message = "Cannot decode RGB PNG") { if(FAILED(result)) throw Error("archive_image_invalid",message); }
struct Apartment {
    bool owned = false;
    Apartment() { auto r = RoInitialize(RO_INIT_MULTITHREADED); if(FAILED(r) && r != RPC_E_CHANGED_MODE) hr(r); owned=SUCCEEDED(r); }
    ~Apartment(){ if(owned) { winrt::clear_factory_cache(); RoUninitialize(); } }
};
Frame read_image(const fs::path& path, int width, int height, const GUID& expected_container) {
    const bool jpeg = expected_container == GUID_ContainerFormatJpeg;
    auto check = [jpeg](HRESULT result){ hr(result,jpeg ? "Cannot decode JPEG" : "Cannot decode RGB PNG"); };
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder));
    GUID container{}; check(decoder->GetContainerFormat(&container));
    if(container != expected_container) throw Error("archive_image_invalid",jpeg ? "Frame file must contain a JPEG" : "raw.png must contain a PNG");
    UINT count = 0; check(decoder->GetFrameCount(&count));
    if(count != 1) throw Error("archive_image_invalid",jpeg ? "Expected a single JPEG frame" : "Expected a single PNG frame");
    ComPtr<IWICBitmapFrameDecode> bitmap; check(decoder->GetFrame(0,&bitmap));
    UINT w=0,h=0; check(bitmap->GetSize(&w,&h));
    if(w != static_cast<UINT>(width) || h != static_cast<UINT>(height))
        throw Error("archive_image_dimensions",jpeg ? "JPEG dimensions disagree with metadata" : "PNG dimensions disagree with metadata");
    ComPtr<IWICBitmapSource> pixels=bitmap;
    bool bgr=false;
    if(jpeg) {
        ComPtr<IWICFormatConverter> converter; check(factory->CreateFormatConverter(&converter));
        check(converter->Initialize(bitmap.Get(),GUID_WICPixelFormat24bppRGB,WICBitmapDitherTypeNone,nullptr,0.0,WICBitmapPaletteTypeCustom));
        pixels=converter;
    } else {
        WICPixelFormatGUID format{}; check(bitmap->GetPixelFormat(&format));
        if(format != GUID_WICPixelFormat24bppBGR && format != GUID_WICPixelFormat24bppRGB)
            throw Error("archive_image_format","Expected original RGB8 PNG without alpha or palette");
        bgr=format == GUID_WICPixelFormat24bppBGR;
    }
    Frame frame{width,height,std::vector<std::uint8_t>(static_cast<std::size_t>(width)*height*3)};
    check(pixels->CopyPixels(nullptr,width*3,static_cast<UINT>(frame.rgb.size()),frame.rgb.data()));
    if(bgr)
        for(std::size_t i=0;i<frame.rgb.size();i+=3) std::swap(frame.rgb[i],frame.rgb[i+2]);
    return frame;
}
}
LoadedCapture load_capture_archive(const fs::path& directory) {
    Apartment apartment;
    LoadedCapture loaded; loaded.directory = fs::absolute(directory);
    loaded.metadata_json = read_metadata(loaded.directory / L"metadata.json");
    const auto root = parse_metadata(loaded.metadata_json,"metadata.json");
    try {
        if(integer(root,"schema_version",0,9007199254740991.0) != 2) throw Error("archive_version","Only capture schema 2 is supported");
        loaded.id = text(root,"frame_id"); if(loaded.id.empty()) invalid("frame_id");
        auto& c = loaded.capture;
        c.requested_at=text(root,"request_start"); c.completed_at=text(root,"request_end");
        timestamp(c.requested_at); timestamp(c.completed_at); if(c.completed_at<c.requested_at) invalid("request_end");
        c.method=text(root,"method"); if(c.method != "wgc") invalid("method");
        c.duration_ms=number(root,"duration_ms"); if(c.duration_ms<0) invalid("duration_ms");
        auto backend=object(root,"backend");
        if(text(backend,"name") != "windows-graphics-capture") invalid("backend.name");
        c.backend_version=text(backend,"implementation");
        auto source=object(root,"source_frame");
        if(text(source,"clock") != "qpc" || text(source,"unit") != "100ns") invalid("source_frame");
        const auto time=decimal(source,"time",true);
        if(time>static_cast<std::uint64_t>(INT64_MAX)) invalid("source_frame.time");
        const bool has_time=member(source,"time",JsonValueType::String,true).ValueType()!=JsonValueType::Null;
        if(has_time && time==0) invalid("source_frame.time");
        auto freshness=text(root,"frame_freshness");
        const auto age_value=member(root,"frame_age_ms_at_archive_check",JsonValueType::Number,true);
        if(!has_time) {
            if(freshness!="unknown" || age_value.ValueType()!=JsonValueType::Null) invalid("source_frame timing");
        } else {
            if(age_value.ValueType()==JsonValueType::Null) invalid("frame_age_ms_at_archive_check");
            const double age=number(root,"frame_age_ms_at_archive_check");
            if(age<0 || freshness!=(age<=1000.0 ? "fresh" : "stale")) invalid("source_frame timing");
        }
        auto w=object(root,"window"); auto& window=c.window;
        window.hwnd=integer(w,"hwnd",0,9007199254740991.0); window.pid=static_cast<std::uint32_t>(integer(w,"pid",0,UINT32_MAX));
        window.process_created=decimal(w,"process_created",true);
        window.executable=text(w,"executable",true); window.title=text(w,"title"); window.class_name=text(w,"class");
        auto client=object(w,"client");
        window.left=static_cast<int>(integer(client,"left",INT32_MIN,INT32_MAX)); window.top=static_cast<int>(integer(client,"top",INT32_MIN,INT32_MAX));
        window.width=static_cast<int>(integer(client,"width",1,INT32_MAX)); window.height=static_cast<int>(integer(client,"height",1,INT32_MAX));
        window.visible=boolean(w,"visible"); window.minimized=boolean(w,"minimized"); window.foreground=boolean(w,"foreground");
        window.partly_offscreen=boolean(w,"partly_offscreen"); window.identity_verified=boolean(w,"identity_verified");
        window.cloaked=boolean(w,"cloaked"); window.opacity=text(w,"opacity"); window.visibility=text(w,"visibility");
        window.occluding_hwnd=integer(w,"occluding_hwnd",0,9007199254740991.0,true); window.identity_warning=text(w,"identity_warning",true);
        auto raw=object(root,"raw");
        if(text(raw,"path") != "raw.png") throw Error("archive_path","Only raw.png in the archive directory is supported");
        if(text(raw,"format") != "RGB8") throw Error("archive_image_format","Only RGB8 archives are supported");
        auto width=integer(raw,"width",1,INT32_MAX), height=integer(raw,"height",1,INT32_MAX);
        if(width != window.width || height != window.height) throw Error("archive_image_dimensions","Raw dimensions disagree with source client");
        if(width>dimension_limit || height>dimension_limit || static_cast<std::uint64_t>(width)*height>pixel_limit)
            throw Error("archive_resource_limit","PNG exceeds dimension/pixel limits");
        for(const auto& v:member(root,"attempts",JsonValueType::Array).GetArray()) {
            if(v.ValueType()!=JsonValueType::Object) invalid("attempts");
            auto a=v.GetObject(); Attempt attempt{text(a,"method"),text(a,"status"),text(a,"code"),text(a,"message"),number(a,"duration_ms")};
            if(attempt.duration_ms<0) invalid("attempts.duration_ms"); c.attempts.push_back(std::move(attempt));
        }
        auto perf=object(root,"performance"); nonnegative(perf,"encoding_ms"); nonnegative(perf,"archive_elapsed_ms");
        integer(perf,"parent_peak_working_set_bytes",0,9007199254740991.0,true);
        c.frame.worker_peak_working_set_bytes=integer(perf,"worker_peak_working_set_bytes",0,9007199254740991.0,true);
        const auto png_bytes=integer(perf,"png_bytes",0,9007199254740991.0);
        strings(root,"warnings",c.warnings);
        const auto png=loaded.directory / L"raw.png"; require_file(png,image_limit,"archive_image_missing");
        if(static_cast<std::uintmax_t>(png_bytes) != fs::file_size(png)) throw Error("archive_image_invalid","PNG size disagrees with metadata");
        const auto peak=c.frame.worker_peak_working_set_bytes;
        c.frame=read_image(png,static_cast<int>(width),static_cast<int>(height),GUID_ContainerFormatPng); c.frame.source_time_100ns=static_cast<std::int64_t>(time); c.frame.worker_peak_working_set_bytes=peak;
    } catch(const winrt::hresult_error&) { throw Error("archive_metadata_invalid","Cannot read typed metadata"); }
    return loaded;
}
LoadedCapture load_arkocr_frame(const fs::path& package_directory,int index) {
    Apartment apartment;
    LoadedCapture loaded; loaded.directory=fs::absolute(package_directory);
    const auto manifest_bytes=read_metadata(loaded.directory / L"manifest.json");
    const auto manifest=parse_metadata(manifest_bytes,"manifest.json");
    try {
        const auto schema=matches_text(manifest,L"schema",L"arkocr-package/2") ? "arkocr-package/2" :
                          matches_text(manifest,L"schema",L"arkocr-package/3") ? "arkocr-package/3" : nullptr;
        if(!schema || !matches_text(object(manifest,"capture"),L"format",L"jpeg_q95_444"))
            throw Error("archive_version","Only arkocr-package/2 or /3 with jpeg_q95_444 is supported");
        const auto package_id=text(manifest,"package_id");
        static const std::regex id_pattern(R"(arkocr-[0-9]{8}T[0-9]{6}Z-[0-9a-f]{12})");
        if(!std::regex_match(package_id,id_pattern)) invalid("package_id");
        const auto frame_count=integer(manifest,"frame_count",1,999999);
        const auto game=object(manifest,"game");
        auto& c=loaded.capture;
        c.window.executable=text(game,"exe_name"); c.window.title=text(game,"title"); c.window.class_name=text(game,"class_name");
        if(index<1 || index>frame_count) throw Error("invalid_argument","Frame index is outside the package range.");
        const auto digits=std::to_string(index);
        const auto stem=std::string(6-digits.size(),'0')+digits;
        const auto frames=loaded.directory / L"frames";
        const auto frame_name=stem+".json";
        const auto frame_bytes=read_metadata(frames / frame_name);
        const auto frame=parse_metadata(frame_bytes,frame_name);
        if(integer(frame,"index",1,static_cast<double>(frame_count))!=index) invalid("index");
        c.requested_at=c.completed_at=text(frame,"captured_at_utc"); timestamp(c.requested_at);
        const auto time=decimal(frame,"source_time_100ns");
        if(time>static_cast<std::uint64_t>(INT64_MAX)) invalid("source_time_100ns");
        const auto client=object(frame,"client");
        const auto width=integer(client,"width",1,INT32_MAX), height=integer(client,"height",1,INT32_MAX);
        if(width>dimension_limit || height>dimension_limit || static_cast<std::uint64_t>(width)*height>pixel_limit)
            throw Error("archive_resource_limit","JPEG exceeds dimension/pixel limits");
        c.window.width=static_cast<int>(width); c.window.height=static_cast<int>(height);
        const auto jpeg=frames / (stem+".jpg"); require_file(jpeg,image_limit,"archive_image_missing");
        c.frame=read_image(jpeg,c.window.width,c.window.height,GUID_ContainerFormatJpeg);
        c.frame.source_time_100ns=static_cast<std::int64_t>(time); c.method="arkocr";
        loaded.id=package_id+"/"+stem;
        loaded.package_frame=PackageFrame{package_id,index};
        loaded.metadata_json="{\"source_format\":\""+std::string(schema)+"\",\"frame_index\":"+digits+
            ",\"manifest\":"+one_line_json(manifest_bytes)+",\"frame\":"+one_line_json(frame_bytes)+"}";
    } catch(const winrt::hresult_error&) { throw Error("archive_metadata_invalid","Cannot read typed arkocr metadata"); }
    return loaded;
}
}
