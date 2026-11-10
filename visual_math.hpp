#pragma once

#include <algorithm>
#include <cmath>
#include <charconv>
#include <stdexcept>
#include <string>

namespace psy {
struct Resolution {int width=0,height=0;};
inline Resolution parseResolution(const std::string& text) {
    const auto separator=text.find_first_of("xX");
    Resolution result;
    const auto invalid=[] {throw std::runtime_error("--resolution tarvitsee koon LEVEYSxKORKEUS (320x240–7680x4320)");};
    if(separator==std::string::npos) {invalid();return {};}
    const char* begin=text.data();const char* end=begin+text.size();
    const auto w=std::from_chars(begin,begin+separator,result.width);
    const auto h=std::from_chars(begin+separator+1,end,result.height);
    if(w.ec!=std::errc{} || h.ec!=std::errc{} || w.ptr!=begin+separator || h.ptr!=end
       || result.width<320 || result.width>7680 || result.height<240 || result.height>4320) invalid();
    return result;
}
struct TunnelPhase {double mix,time;int direction,palette;};
inline double smoothStep(double value) {
    const double x=std::clamp(value,0.0,1.0);
    return x*x*(3-2*x);
}
// 32 sekunnin jaksossa tähti herää kohdassa 12 s, kasvaa 3 s, on vahva 5 s
// ja häviää 3 s. Pehmeä verhokäyrä estää kuvan äkillisen napsahduksen.
inline double pinchEnvelope(double seconds) {
    const double phase=seconds-std::floor(seconds/32.0)*32.0;
    return smoothStep((phase-12.0)/3.0)*smoothStep((23.0-phase)/3.0);
}
inline TunnelPhase tunnelPhase(double seconds) {
    const double cycle=std::floor(seconds/36.0),phase=seconds-cycle*36.0;
    const double mix=smoothStep((phase-16)/3)*smoothStep((30-phase)/3);
    // 9 palettia ja 2 suuntaa käyvät läpi kaikki 18 yhdistelmää.
    const int variation=static_cast<int>(std::fmod(cycle,18.0));
    return {mix,phase,variation%2?-1:1,variation%9};
}
struct Presentation {int x,y,width,height;};
inline Presentation fitPresentation(int width,int height,int designWidth,int designHeight) {
    const double scale=std::min(width/static_cast<double>(designWidth),height/static_cast<double>(designHeight));
    const int w=std::max(1,static_cast<int>(std::round(designWidth*scale)));
    const int h=std::max(1,static_cast<int>(std::round(designHeight*scale)));
    return {(width-w)/2,(height-h)/2,w,h};
}
struct WarpedPoint {double x,y,radius;};
inline WarpedPoint pinchPoint(double x,double y,double radius,double cos12,double sin12,
                             double amount,double phaseCos,double phaseSin) {
    // cos(12*kulma-vaihe) tuottaa täsmälleen 12 vetosuuntaa ympyrälle.
    // Käänteinen koordinaattimuunnos kysyy, mistä alkuperäisen plasman kohdasta
    // tämän pikselin väri luetaan. Pieni tangentin suuntainen vääntö elävöittää sakaroita.
    const double spoke=cos12*phaseCos+sin12*phaseSin;
    const double twist=amount*0.045*(sin12*phaseCos-cos12*phaseSin);
    const double stretch=1-amount*0.28*spoke;
    return {x*stretch-y*twist,y*stretch+x*twist,radius*std::hypot(stretch,twist)};
}
} // namespace psy
