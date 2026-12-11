#include "game.hpp"
#include "high_scores.hpp"
#include "visual_math.hpp"

#include <SDL.h>
#include <SDL_mixer.h>
#include <SDL_ttf.h>

#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace {
using namespace psy;
constexpr double Pi = 3.14159265358979323846;
constexpr int DefaultFPS = 120;

// C-kirjastojen resurssit tarvitsevat omat vapautusfunktionsa. unique_ptr
// kutsuu oikeaa funktiota myös poikkeuksessa. .get() vain lainaa osoittimen.
using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
using Font = std::unique_ptr<TTF_Font, decltype(&TTF_CloseFont)>;
using Sound = std::unique_ptr<Mix_Chunk, decltype(&Mix_FreeChunk)>;
using Music = std::unique_ptr<Mix_Music, decltype(&Mix_FreeMusic)>;

void check(bool ok, const std::string& operation) {
    if (!ok) throw std::runtime_error(operation + ": " + SDL_GetError());
}
struct Libraries {
    Libraries() {
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0, "SDL_Init");
        if (TTF_Init() != 0) {
            const std::string error = TTF_GetError();
            SDL_Quit(); throw std::runtime_error("TTF_Init: " + error);
        }
    }
    ~Libraries() { TTF_Quit(); SDL_Quit(); }
};

double randomReal(double low, double high) {
    static std::mt19937 random{std::random_device{}()};
    return std::uniform_real_distribution<double>(low, high)(random);
}
double clamp01(double x) { return std::clamp(x, 0.0, 1.0); }
double easeBack(double x) { return 1 + 2.70158 * std::pow(x - 1, 3) + 1.70158 * std::pow(x - 1, 2); }
double easeCubic(double x) { return 1 - std::pow(1 - x, 3); }
Uint8 byte(double x) { return static_cast<Uint8>(std::clamp(std::lround(x), 0L, 255L)); }
SDL_Color hsv(double h, double s = 1, double v = 1, Uint8 alpha = 255) {
    // C++:n fmod voi palauttaa negatiivisen luvun. floor takaa tässä h:n
    // välille [0,1), kuten Pythonin h % 1.0.
    h -= std::floor(h);
    const double sector = h * 6;
    const int i = static_cast<int>(sector);
    const double f = sector - i, p = v * (1-s), q = v * (1-s*f), t = v * (1-s*(1-f));
    double r = 0, g = 0, b = 0;
    switch (i % 6) {
    case 0: r=v; g=t; b=p; break; case 1: r=q; g=v; b=p; break;
    case 2: r=p; g=v; b=t; break; case 3: r=p; g=q; b=v; break;
    case 4: r=t; g=p; b=v; break; default: r=v; g=p; b=q; break;
    }
    return {byte(r*255), byte(g*255), byte(b*255), alpha};
}
std::string number(std::int64_t value) {
    std::string text = std::to_string(value);
    for (int pos = static_cast<int>(text.size()) - 3; pos > 0; pos -= 3) text.insert(pos, ",");
    return text;
}
Texture makeTexture(SDL_Renderer* r, int width, int height, int access) {
    Texture result(SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, access, width, height), SDL_DestroyTexture);
    check(result != nullptr, "Tekstuurin luonti");
    return result;
}

class Audio {
    bool available_ = false;
    std::map<std::string, Sound> sounds_;
    Music music_{nullptr, Mix_FreeMusic};
public:
    Audio(const std::filesystem::path& assets, bool enabled) {
        if (!enabled) return;
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0 || Mix_OpenAudio(44100, AUDIO_S16SYS, 2, 1024) != 0) {
            std::cerr << "[AUDIO] Ääni ei ole käytettävissä: " << SDL_GetError() << '\n';
            return;
        }
        available_ = true;
        Mix_AllocateChannels(32);
        const std::map<std::string, std::string> names{{"clear","new_linescore.wav"},
            {"level","levelup.wav"},{"gameover","gameover.wav"},{"start","start.wav"},{"drop","drop.wav"}};
        for (const auto& [name, file] : names) {
            Sound sound(Mix_LoadWAV((assets / file).string().c_str()), Mix_FreeChunk);
            if (!sound) std::cerr << "[AUDIO] " << file << ": " << Mix_GetError() << '\n';
            sounds_.emplace(name, std::move(sound));
        }
        music_.reset(Mix_LoadMUS((assets / "background_ambient.wav").string().c_str()));
        if (music_) { Mix_VolumeMusic(MIX_MAX_VOLUME); Mix_PlayMusic(music_.get(), -1); }
        else std::cerr << "[AUDIO] Taustamusiikki: " << Mix_GetError() << '\n';
    }
    ~Audio() {
        if (available_) {
            // Äänet on pysäytettävä ennen kuin niiden muistia vapautetaan.
            Mix_HaltMusic(); Mix_HaltChannel(-1);
            music_.reset(); sounds_.clear(); Mix_CloseAudio();
        }
    }
    void play(const std::string& name, double volume) {
        const auto found = sounds_.find(name);
        if (!available_ || found == sounds_.end() || !found->second) return;
        const int channel = Mix_PlayChannel(-1, found->second.get(), 0);
        if (channel >= 0) Mix_Volume(channel, static_cast<int>(clamp01(volume) * MIX_MAX_VOLUME));
    }
};

class Plasma {
    struct Point { double radius, angle, diagonal, x, y, cos12, sin12, depth; };
    std::vector<Point> geometry_;
    std::vector<Uint32> pixels_;
    Texture texture_{nullptr, SDL_DestroyTexture};
    double time_ = 0;
    int width_=0,height_=0;
public:
    explicit Plasma(SDL_Renderer* r) { resize(r,Width,Height); }
    void resize(SDL_Renderer* r,int renderWidth,int renderHeight) {
        const int w=std::max(1,(renderWidth+3)/4),h=std::max(1,(renderHeight+3)/4);
        if(w==width_ && h==height_) return;
        width_=w;height_=h;geometry_.clear();pixels_.resize(w*h);
        texture_=makeTexture(r,w,h,SDL_TEXTUREACCESS_STREAMING);
        // Säde, kulma ja diagonaalin vaihe riippuvat vain koordinaateista.
        // sqrt/atan2 lasketaan kerran eikä jokaiselle pikselille joka ruudulla.
        geometry_.reserve(pixels_.size());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double nx = (x - w / 2.0) / h;
                const double ny = (y - h / 2.0) / h;
                const double radius=std::hypot(nx,ny),angle=std::atan2(ny,nx);
                geometry_.push_back({radius,angle,(nx+ny)*15,nx,ny,std::cos(angle*12),
                                     std::sin(angle*12),1/(radius+0.055)});
            }
        check(SDL_SetTextureScaleMode(texture_.get(), SDL_ScaleModeLinear) == 0, "Plasman suodatus");
    }
    double time() const { return time_; }
    void setTime(double time) { time_=time; }
    void update(double dt) { time_ += dt; }
    void draw(SDL_Renderer* r, int level, bool tunnel=false) {
        std::vector<double> waveX(width_),waveY(height_);
        for (int x=0; x<width_; ++x)
            waveX[x] = std::sin((x-width_/2.0)/height_*18 + time_*1.9);
        for (int y=0; y<height_; ++y)
            waveY[y] = std::sin((y-height_/2.0)/height_*21 - time_*1.45);

        // Kontrasti hengittää hitaasti: välillä pehmeää plasmaa, välillä
        // tummia laaksoja ja kirkkaita harjanteita. Pelilauta pysyy erikseen tummana.
        const double contrast = 0.5 + 0.5 * std::sin(time_ * 0.63);
        const double intensity = 1 + std::min(level, 15) * 0.025;
        const double saturation = 0.86 + contrast * 0.13;
        const double pinch=pinchEnvelope(time_);
        const auto transition=tunnelPhase(time_);
        const double tunnelMix=tunnel?1:transition.mix;
        const double travel=tunnel?time_:transition.time*transition.direction;
        const int palette=tunnel?0:transition.palette;
        constexpr std::array<double,9> tunnelHues{0,0,0,2.0/3,1.0/6,1.0/3,5.0/6,0.5,0.25};
        const double phaseCos=std::cos(time_*0.22),phaseSin=std::sin(time_*0.22);
        for (int y=0; y<height_; ++y) {
            for (int x=0; x<width_; ++x) {
                const auto index = static_cast<std::size_t>(y) * width_ + x;
                const auto& point = geometry_[index];
                SDL_Color wall{};
                if(tunnelMix>0) {
                    // Syvyys kasvaa keskustaa kohti. Syvyyden ja kulman aallot
                    // näyttävät katsojaa kohti virtaavilta tunnelin seinämiltä.
                    const double rings=std::sin(point.depth*3.2-travel*3.4
                        +std::sin(point.angle*5+travel*0.65)*1.1);
                    const double ribs=std::sin(point.angle*12+point.depth*0.8-travel*0.5);
                    const double shade=std::clamp(0.12+0.26*(rings*0.5+0.5)
                        +0.10*ribs,0.025,0.52)
                        *smoothStep(point.radius/0.10);
                    if(palette==0) {const auto grey=byte(shade*255);wall={grey,grey,grey,255};}
                    else {
                        const double h=palette==1?point.depth*0.075+point.angle/(2*Pi)+travel*0.14:tunnelHues[palette];
                        wall=hsv(h,0.95,std::min(0.90,shade*1.8));
                    }
                    if(tunnelMix>=1) {
                        pixels_[index]=0xff000000u|(Uint32{wall.r}<<16)|(Uint32{wall.g}<<8)|wall.b;
                        continue;
                    }
                }
                double value = waveX[x] + waveY[y]
                    + std::sin(point.diagonal + time_*1.2)
                    + std::sin(point.radius*47 - time_*4.2 + point.angle*3);
                double radius=point.radius;
                if(pinch>0.0001) {
                    const auto warped=pinchPoint(point.x,point.y,point.radius,point.cos12,point.sin12,
                                                 pinch,phaseCos,phaseSin);
                    radius=warped.radius;
                    value=std::sin(warped.x*18+time_*1.9)+std::sin(warped.y*21-time_*1.45)
                        +std::sin((warped.x+warped.y)*15+time_*1.2)
                        +std::sin(radius*47-time_*4.2+point.angle*3);
                }
                // Värikierto on alkuperäistä nopeampi; myös paletin leveys elää.
                const double h = value*(0.075+0.045*contrast) + radius*0.42
                    + time_*0.105 + std::sin(time_*0.47)*0.13;
                const double normalized = clamp01((value+4)/8);
                const double shaped = std::pow(normalized, 1.0 + contrast*1.65);
                const double brightness = std::clamp((0.13 - contrast*0.10
                    + shaped*(0.48+contrast*0.50))*intensity, 0.025, 0.90);
                auto color = hsv(h, saturation, brightness);
                // RGB-ristihäivytys pitää paletin vaihdon jatkuvana myös silloin,
                // kun tunnelin ja tavallisen plasman sävyt ovat aivan eri värejä.
                if(tunnelMix>0) color={byte(color.r+(wall.r-color.r)*tunnelMix),
                    byte(color.g+(wall.g-color.g)*tunnelMix),byte(color.b+(wall.b-color.b)*tunnelMix),255};
                pixels_[index] = 0xff000000u | (Uint32{color.r}<<16) | (Uint32{color.g}<<8) | color.b;
            }
        }
        check(SDL_UpdateTexture(texture_.get(), nullptr, pixels_.data(), width_*sizeof(Uint32)) == 0,
              "Plasman pikselisiirto");
        check(SDL_RenderCopy(r, texture_.get(), nullptr, nullptr) == 0, "Plasman piirto");
    }
};

struct Particle { double x,y,vx,vy,hue,life,maxLife,radius,gravity; };
struct Popup { std::string text,sub; double hue,age=0,duration=1.35; bool level=false; };
struct Pulse { double hue,age=0,duration=0.45; int strength=95; };
struct Effects {
    std::vector<Particle> particles;
    std::vector<Popup> popups;
    std::vector<Pulse> pulses;
    double shakeStrength=0, shakeDuration=0, shakeRemaining=0;
    void shake(double strength, double duration) {
        shakeStrength=std::max(shakeStrength,strength);
        shakeDuration=std::max(shakeDuration,duration);
        shakeRemaining=std::max(shakeRemaining,duration);
    }
    void receive(Game& game, Audio& audio) {
        for (const auto& event : game.events) {
            switch (event.type) {
            case EventType::Reset:
                particles.clear(); popups.clear(); pulses.clear();
                shakeStrength=shakeDuration=shakeRemaining=0;
                audio.play("start",0.55); break;
            case EventType::Drop:
                audio.play("drop",event.amount ? std::clamp(0.35+event.amount*0.025,0.35,0.85) : 0.28);
                if (event.amount) shake(std::clamp(2+event.amount*0.28,2.0,7.0),0.13);
                break;
            case EventType::GameOver:
                audio.play("gameover",0.9); pulses.push_back({randomReal(0,1),0,0.45,155}); break;
            case EventType::LevelUp:
                popups.push_back({"LEVEL "+std::to_string(event.amount),"",randomReal(0,1),0,1.8,true});
                pulses.push_back({randomReal(0,1),0,0.75,125}); audio.play("level",0.85); break;
            case EventType::Clear: {
                static const std::array<std::string,5> names{"","SINGLE","DOUBLE","TRIPLE","PSYTRIS!"};
                std::string sub=names.at(event.amount);
                if (event.combo>1) sub+="  COMBO x"+std::to_string(event.combo);
                popups.push_back({"+"+number(event.points),sub,randomReal(0,1)});
                pulses.push_back({randomReal(0,1),0,0.45,60+event.amount*18});
                constexpr std::array<double,5> strengths{0,2,3.5,5,8.5}, durations{0,0.10,0.14,0.18,0.26};
                shake(strengths.at(event.amount),durations.at(event.amount));
                audio.play("clear",std::min(1.0,0.50+event.amount*0.12));
                for (int row : event.rows) for (int col=0; col<Cols; ++col)
                    for (int i=0; i<7+event.amount*2; ++i) {
                        const double angle=randomReal(-Pi,Pi), speed=randomReal(70,250+event.amount*65);
                        const double life=randomReal(0.45,1.05);
                        particles.push_back({BoardX+(col+0.5)*Cell, BoardY+(row-Hidden+0.5)*Cell,
                            std::cos(angle)*speed,std::sin(angle)*speed*0.66,
                            col/double(Cols)+i*0.035+randomReal(0,0.08),life,life,
                            randomReal(1.4,3.5+event.amount*0.35),randomReal(20,95)});
                    }
                break;
            }
            }
        }
        game.events.clear();
    }
    void update(double dt) {
        for (auto& p:particles) {
            p.life-=dt; const double drag=std::pow(0.985,dt*60);
            p.vx*=drag; p.vy=p.vy*drag+p.gravity*dt; p.x+=p.vx*dt; p.y+=p.vy*dt;
        }
        // erase-remove on C++17:n tapa suodattaa vektori paikallaan:
        // remove_if siirtää säilytettävät alkuun, erase lyhentää vektorin.
        particles.erase(std::remove_if(particles.begin(),particles.end(),
            [](const Particle& p){return p.life<=0;}),particles.end());
        for (auto& p:popups) p.age+=dt;
        popups.erase(std::remove_if(popups.begin(),popups.end(),
            [](const Popup& p){return p.age>=p.duration;}),popups.end());
        for (auto& p:pulses) p.age+=dt;
        pulses.erase(std::remove_if(pulses.begin(),pulses.end(),
            [](const Pulse& p){return p.age>=p.duration;}),pulses.end());
        shakeRemaining=std::max(0.0,shakeRemaining-dt);
        if (shakeRemaining==0) shakeStrength=shakeDuration=0;
    }
    SDL_Point offset() const {
        const double strength=shakeDuration>0 ? shakeStrength*std::pow(shakeRemaining/shakeDuration,2) : 0;
        return {static_cast<int>(std::round(randomReal(-strength,strength))),
                static_cast<int>(std::round(randomReal(-strength,strength)))};
    }
};

class Painter {
    SDL_Renderer* renderer_; // Lainattu osoitin: pääohjelma omistaa piirtäjän.
    std::filesystem::path fontPath_;
    std::map<int, Font> fonts_;
    double pixelScale_=1,originX_=0,originY_=0;
    struct Label {
        Texture text{nullptr,SDL_DestroyTexture}, outline{nullptr,SDL_DestroyTexture};
        Texture shadow{nullptr,SDL_DestroyTexture};
        double w=0,h=0,ow=0,oh=0,sw=0,sh=0;
    };
    std::map<std::pair<int,std::string>,Label> labels_;
    Texture block_{nullptr,SDL_DestroyTexture};
    Texture particle_{nullptr,SDL_DestroyTexture};
    Texture blockHighlights_{nullptr,SDL_DestroyTexture};
    Texture blockShadows_{nullptr,SDL_DestroyTexture};
    void color(SDL_Color c, SDL_BlendMode blend=SDL_BLENDMODE_BLEND) {
        check(SDL_SetRenderDrawBlendMode(renderer_,blend)==0,"Sekoitustila");
        check(SDL_SetRenderDrawColor(renderer_,c.r,c.g,c.b,c.a)==0,"Piirtoväri");
    }
    TTF_Font* font(int size) {
        auto found=fonts_.find(size);
        if (found!=fonts_.end()) return found->second.get();
        Font f(TTF_OpenFont(fontPath_.string().c_str(),std::max(1,static_cast<int>(std::round(size*pixelScale_)))),TTF_CloseFont);
        check(f!=nullptr,"Fontin avaaminen");
        auto [inserted,ok]=fonts_.emplace(size,std::move(f));
        (void)ok; return inserted->second.get();
    }
    Label& label(int size,const std::string& text) {
        const auto key=std::make_pair(size,text);
        auto found=labels_.find(key);
        if(found!=labels_.end()) return found->second;
        // Pisteiden vaihtuessa syntyy uusia tekstejä. Rajattu välimuisti
        // estää pitkän peli-istunnon kasvattamasta tekstuurimuistia loputtomasti.
        if(labels_.size()>=512) labels_.clear();
        auto* f=font(size);
        TTF_SetFontOutline(f,0);
        Surface s(TTF_RenderUTF8_Blended(f,text.c_str(),{255,255,255,255}),SDL_FreeSurface);
        check(s!=nullptr,"Tekstin rasterointi");
        Label result;
        result.w=s->w/pixelScale_; result.h=s->h/pixelScale_;
        result.text.reset(SDL_CreateTextureFromSurface(renderer_,s.get()));
        check(result.text!=nullptr,"Tekstitekstuuri");
        if(size==144) {
            // Drop shadow: 4 px oikealle, 4 px alas, pehmennys 4 px.
            // Varjo tehdään glyphin alphasta oikeassa piirtoresoluutiossa.
            Surface rgba(SDL_ConvertSurfaceFormat(s.get(),SDL_PIXELFORMAT_ARGB8888,0),SDL_FreeSurface);
            check(rgba!=nullptr,"Logon varjon maski");
            const int w=s->w+8,h=s->h+8;
            std::vector<double> mask(w*h),horizontal(w*h);
            for(int y=0;y<s->h;++y) {
                const auto* row=reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(rgba->pixels)+y*rgba->pitch);
                for(int x=0;x<s->w;++x) mask[(y+4)*w+x+4]=(row[x]>>24)/255.0;
            }
            std::array<double,9> weights{};double sum=0;
            for(int k=-4;k<=4;++k) {weights[k+4]=std::exp(-k*k/8.0);sum+=weights[k+4];}
            for(auto& weight:weights) weight/=sum;
            for(int y=0;y<h;++y) for(int x=0;x<w;++x)
                for(int k=-4;k<=4;++k) if(x+k>=0 && x+k<w) horizontal[y*w+x]+=mask[y*w+x+k]*weights[k+4];
            std::vector<Uint32> shadow(w*h);
            for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
                double alpha=0;
                for(int k=-4;k<=4;++k) if(y+k>=0 && y+k<h) alpha+=horizontal[(y+k)*w+x]*weights[k+4];
                // Vahvistetaan myös varjon pehmeää reunaa, jotta se erottuu
                // kirkkaasta tunnelista. Varjo pysyy kirjaimen muotoisena.
                shadow[y*w+x]=Uint32{byte(clamp01(alpha*1.8)*255)}<<24;
            }
            result.shadow=makeTexture(renderer_,w,h,SDL_TEXTUREACCESS_STATIC);
            check(SDL_UpdateTexture(result.shadow.get(),nullptr,shadow.data(),w*sizeof(Uint32))==0,"Logon varjo");
            check(SDL_SetTextureBlendMode(result.shadow.get(),SDL_BLENDMODE_BLEND)==0,"Varjon alpha");
            result.sw=w/pixelScale_;result.sh=h/pixelScale_;
        }
        TTF_SetFontOutline(f,std::max(1,static_cast<int>(std::round(2*pixelScale_))));
        s.reset(TTF_RenderUTF8_Blended(f,text.c_str(),{0,0,0,255}));
        TTF_SetFontOutline(f,0);
        check(s!=nullptr,"Tekstin reunus");
        result.ow=s->w/pixelScale_; result.oh=s->h/pixelScale_;
        result.outline.reset(SDL_CreateTextureFromSurface(renderer_,s.get()));
        check(result.outline!=nullptr,"Reunustekstuuri");
        return labels_.emplace(key,std::move(result)).first->second;
    }
    void copy(SDL_Texture* texture,double x,double y,double w,double h,double angle=0) {
        SDL_FRect destination{static_cast<float>(originX_+x*pixelScale_),static_cast<float>(originY_+y*pixelScale_),
                              static_cast<float>(w*pixelScale_),static_cast<float>(h*pixelScale_)};
        check(SDL_RenderCopyExF(renderer_,texture,nullptr,&destination,-angle,nullptr,SDL_FLIP_NONE)==0,
              "Tekstuurin piirto");
    }
public:
    Painter(SDL_Renderer* r,std::filesystem::path fontPath):renderer_(r),fontPath_(std::move(fontPath)) {
        buildBlocks();
        particle_=makeTexture(r,64,64,SDL_TEXTUREACCESS_STATIC);
        std::array<Uint32,64*64> pixels{};
        for(int y=0;y<64;++y) for(int x=0;x<64;++x) {
            const double radius=std::hypot(x-31.5,y-31.5)/8;
            double a=0;
            if(radius<4) a=0.09;
            if(radius<3) a=0.18;
            if(radius<2) a=0.27;
            if(radius<1) a=1;
            pixels[y*64+x]=(Uint32{byte(a*255)}<<24)|0x00ffffffu;
        }
        check(SDL_UpdateTexture(particle_.get(),nullptr,pixels.data(),64*sizeof(Uint32))==0,"Partikkelin lataus");
        check(SDL_SetTextureBlendMode(particle_.get(),SDL_BLENDMODE_ADD)==0,"Partikkelin sekoitus");
    }
    void buildBlocks() {
        const int side=std::max(1,static_cast<int>(std::ceil(64*pixelScale_)));
        std::vector<Uint32> body(side*side),sheen(side*side),shadow(side*side);
        for(int y=0;y<side;++y) for(int x=0;x<side;++x) {
            const double px=(x+0.5)/pixelScale_,py=(y+0.5)/pixelScale_;
            const double qx=std::abs(px-32)-11,qy=std::abs(py-32)-11;
            const double distance=std::hypot(std::max(0.0,qx),std::max(0.0,qy))+std::min(std::max(qx,qy),0.0)-5;
            const double coverage=clamp01(0.5-distance*pixelScale_);
            const double dx=px-32,dy=py-32,radius=std::hypot(dx,dy);
            // 32 px:n laatassa 21 px:n pyöreä syvennys jättää 5,5 px reunat.
            // Normaalin suunta kääntyy kuopan sisäpinnalla: ylävasen seinämä
            // varjostuu ja alaoikea saa valoa. Keskusta pysyy täysin peittävänä.
            constexpr double cavityRadius=10.5;
            double brightness=0.98;
            if(radius<cavityRadius) {
                const double nx=dx/cavityRadius,ny=dy/cavityRadius;
                const double nz=std::sqrt(std::max(0.0,1-nx*nx-ny*ny));
                const double light=std::max(0.0,0.45*nx+0.60*ny+0.66*nz);
                brightness=0.55+0.43*light;
            }
            const double rim=clamp01(1.1+distance)*coverage;
            const double innerLip=std::exp(-std::pow((radius-cavityRadius)/0.65,2))
                *std::max(0.0,(dx+dy)/std::max(1.0,radius)*0.70)*coverage;
            const int index=y*side+x;
            const Uint32 value=byte(brightness*255);
            body[index]=(Uint32{byte(coverage*255)}<<24)|(value<<16)|(value<<8)|value;
            sheen[index]=(Uint32{byte(coverage*std::min(155.0,100*rim+100*innerLip))}<<24)|0x00ffffffu;
            const double upperLeft=clamp01((-dx-dy)/18.0);
            shadow[index]=Uint32{byte(coverage*upperLeft*(30+55*rim))}<<24;
        }
        block_=makeTexture(renderer_,side,side,SDL_TEXTUREACCESS_STATIC);
        blockHighlights_=makeTexture(renderer_,side,side,SDL_TEXTUREACCESS_STATIC);
        blockShadows_=makeTexture(renderer_,side,side,SDL_TEXTUREACCESS_STATIC);
        check(SDL_UpdateTexture(blockShadows_.get(),nullptr,shadow.data(),side*sizeof(Uint32))==0,"Palikan varjot");
        check(SDL_SetTextureBlendMode(blockShadows_.get(),SDL_BLENDMODE_BLEND)==0,"Varjon alpha");
        check(SDL_UpdateTexture(block_.get(),nullptr,body.data(),side*sizeof(Uint32))==0,"Koverretun palikan runko");
        check(SDL_UpdateTexture(blockHighlights_.get(),nullptr,sheen.data(),side*sizeof(Uint32))==0,"Palikan reunavalot");
        check(SDL_SetTextureBlendMode(block_.get(),SDL_BLENDMODE_BLEND)==0,"Palikan reunan alpha");
        check(SDL_SetTextureBlendMode(blockHighlights_.get(),SDL_BLENDMODE_BLEND)==0,"Heijastusten alpha");
    }
    void setResolution(int width,int height) {
        const auto fit=fitPresentation(width,height,Width,Height);
        const double scale=std::min(width/static_cast<double>(Width),height/static_cast<double>(Height));
        originX_=fit.x;originY_=fit.y;
        if(std::abs(pixelScale_-scale)>1e-9) {
            pixelScale_=scale;labels_.clear();fonts_.clear();buildBlocks();
        }
    }
    void line(int x1,int y1,int x2,int y2) {
        SDL_RenderDrawLineF(renderer_,static_cast<float>(originX_+x1*pixelScale_),static_cast<float>(originY_+y1*pixelScale_),
                            static_cast<float>(originX_+x2*pixelScale_),static_cast<float>(originY_+y2*pixelScale_));
    }
    void rounded(SDL_Rect rect,int radius,SDL_Color c,bool outline=false) {
        rect={static_cast<int>(std::round(originX_+rect.x*pixelScale_)),static_cast<int>(std::round(originY_+rect.y*pixelScale_)),
              std::max(1,static_cast<int>(std::round(rect.w*pixelScale_))),std::max(1,static_cast<int>(std::round(rect.h*pixelScale_)))};
        radius=static_cast<int>(std::round(radius*pixelScale_));
        radius=std::min({radius,rect.w/2,rect.h/2});
        color(c);
        // Pyöristetty suorakulmio vaakasuorina juovina. Kulman sisennys
        // saadaan ympyrän yhtälöstä. Tätä käytetään myös palikan välimuistikuvaan.
        for(int y=0;y<rect.h;++y) {
            int inset=0;
            if(y<radius || y>=rect.h-radius) {
                const double dy=y<radius ? radius-y-0.5 : y-(rect.h-radius)+0.5;
                inset=static_cast<int>(std::ceil(radius-std::sqrt(std::max(0.0,radius*radius-dy*dy))));
            }
            if(outline && y>0 && y<rect.h-1) {
                SDL_RenderDrawPoint(renderer_,rect.x+inset,rect.y+y);
                SDL_RenderDrawPoint(renderer_,rect.x+rect.w-1-inset,rect.y+y);
            } else SDL_RenderDrawLine(renderer_,rect.x+inset,rect.y+y,rect.x+rect.w-1-inset,rect.y+y);
        }
    }
    void text(const std::string& value,int size,double x,double y,SDL_Color c={255,255,255,255},
              bool centered=false,double scale=1,double angle=0,bool outlined=false) {
        if(value.empty()) return;
        auto& item=label(size,value);
        if(!centered) {x+=item.w*scale/2; y+=item.h*scale/2;}
        if(outlined) {
            check(SDL_SetTextureAlphaMod(item.outline.get(),c.a)==0,"Tekstin reunuksen alpha");
            copy(item.outline.get(),x-item.ow*scale/2,y-item.oh*scale/2,item.ow*scale,item.oh*scale,angle);
        }
        check(SDL_SetTextureColorMod(item.text.get(),c.r,c.g,c.b)==0,"Tekstin väri");
        check(SDL_SetTextureAlphaMod(item.text.get(),c.a)==0,"Tekstin alpha");
        copy(item.text.get(),x-item.w*scale/2,y-item.h*scale/2,item.w*scale,item.h*scale,angle);
    }
    void block(int gx,int gy,char kind,bool ghost=false,double progress=-1,double colourHue=-1,double brightness=1) {
        if(gy<Hidden) return;
        const int x=BoardX+gx*Cell,y=BoardY+(gy-Hidden)*Cell;
        (void)colourHue;(void)brightness;
        const auto rgb=PieceRGB[kindIndex(kind)];
        if(ghost) {rounded({x+5,y+5,Cell-10,Cell-10},5,{byte(rgb[0]*.75),byte(rgb[1]*.75),byte(rgb[2]*.75),90},true);return;}
        const bool clearing=progress>=0;
        const double size=clearing ? 1+std::sin(progress*Pi)*0.38 : 1;
        const double rotation=clearing ? std::sin(progress*Pi*5+gx)*12 : 0;
        auto c=clearing?hsv(gx/double(Cols)+progress*1.8,0.92,1):SDL_Color{rgb[0],rgb[1],rgb[2],255};
        if(clearing) {
            const double white=std::sin(progress*Pi);
            c.r=byte(c.r+(255-c.r)*white); c.g=byte(c.g+(255-c.g)*white); c.b=byte(c.b+(255-c.b)*white);
        }
        check(SDL_SetTextureColorMod(block_.get(),c.r,c.g,c.b)==0,"Palikan väri");
        check(SDL_SetTextureBlendMode(block_.get(),clearing?SDL_BLENDMODE_ADD:SDL_BLENDMODE_BLEND)==0,"Palikan sekoitus");
        copy(block_.get(),x+Cell/2-32*size,y+Cell/2-32*size,64*size,64*size,rotation);
        copy(!clearing&&(kind=='I'||kind=='O')?blockShadows_.get():blockHighlights_.get(),x+Cell/2-32*size,y+Cell/2-32*size,64*size,64*size,rotation);
    }
    void preview(char kind,int cx,int cy,int cell,double colourHue=-1,double brightness=1) {
        if(!kind) return;
        const auto cells=Piece{kind}.cells();
        int minX=4,maxX=0,minY=4,maxY=0;
        for(auto [x,y]:cells) {minX=std::min(minX,x);maxX=std::max(maxX,x);minY=std::min(minY,y);maxY=std::max(maxY,y);}
        for(auto [x,y]:cells) {
            SDL_Rect rect{cx-(maxX-minX+1)*cell/2+(x-minX)*cell+1,
                          cy-(maxY-minY+1)*cell/2+(y-minY)*cell+1,cell-2,cell-2};
            const double size=(cell-2)/32.0;
            (void)colourHue;(void)brightness;
            const auto rgb=PieceRGB[kindIndex(kind)];
            const SDL_Color c{rgb[0],rgb[1],rgb[2],255};
            check(SDL_SetTextureColorMod(block_.get(),c.r,c.g,c.b)==0,"Esikatselun väri");
            check(SDL_SetTextureBlendMode(block_.get(),SDL_BLENDMODE_BLEND)==0,"Esikatselun alpha");
            const double left=rect.x+rect.w/2.0-32*size,top=rect.y+rect.h/2.0-32*size;
            copy(block_.get(),left,top,64*size,64*size);copy((kind=='I'||kind=='O')?blockShadows_.get():blockHighlights_.get(),left,top,64*size,64*size);
        }
    }
    void boardFrame(double time) {
        for(int layer=8;layer>=1;--layer)
            rounded({BoardX-17+layer,BoardY-17+layer,BoardWidth+34-layer*2,BoardHeight+34-layer*2},
                    18,hsv(time*0.05+layer/8.0,1,1,byte(8+layer*3)),true);
        // Lasin alta täytyy näkyä plasmaa: lähes peittävä lautapohja
        // pimensi aiemmin myös täysin oikein alpha-sekoitetut palikat.
        rounded({BoardX-9,BoardY-9,BoardWidth+18,BoardHeight+18},10,{2,4,12,100});
        color({100,150,255,22});
        for(int x=0;x<=Cols;++x) line(BoardX+x*Cell,BoardY,BoardX+x*Cell,BoardY+BoardHeight);
        color({255,100,220,18});
        for(int y=0;y<=Rows-Hidden;++y) line(BoardX,BoardY+y*Cell,BoardX+BoardWidth,BoardY+y*Cell);
    }
    void panel(SDL_Rect rect,const std::string& title,double h) {
        rounded(rect,14,{2,4,14,205});rounded(rect,14,hsv(h,1,1,105),true);
        text(title,17,rect.x+12,rect.y+9,hsv(h));
    }
    void ui(Game& game,double time) {
        const double h=time*0.06;
        text("PSYTRIS",54,Width/2,47,hsv(h),true);
        panel({28,118,180,132},"SCORE",h+0.10);
        panel({28,270,180,142},"HOLD",h+0.28);
        panel({Width-208,118,180,385},"NEXT",h+0.46);
        panel({Width-208,523,180,172},"STATUS",h+0.64);
        text(number(game.score),28,118,194,{255,255,255,255},true);
        preview(game.held,118,356,25,game.heldHue,game.heldBrightness);
        const auto next=game.bag.previewPieces();
        for(std::size_t i=0;i<next.size();++i) preview(next[i].kind,Width-118,193+static_cast<int>(i)*61,19,next[i].colourHue,next[i].colourBrightness);
        std::ostringstream speed;speed<<std::fixed<<std::setprecision(3)<<game.fallInterval();
        const std::array<std::string,4> status{"LEVEL   "+std::to_string(game.level),
            "LINES   "+std::to_string(game.lines),"COMBO   "+std::to_string(std::max(0,game.combo-1)),
            "SPEED   "+speed.str()+"s"};
        for(std::size_t i=0;i<status.size();++i) text(status[i],17,Width-193,568+i*27,{225,235,255,255});
        const std::array<std::string,6> controls{"← → / A D   MOVE","↑ / W / X   ROTATE","Z           REVERSE",
            "SPACE       DROP","C / SHIFT   HOLD","P / PAUSE   PAUSE"};
        for(std::size_t i=0;i<controls.size();++i) text(controls[i],17,28,470+i*28,{180,195,225,255});
    }
    void particles(const Effects& effects) {
        for(const auto& p:effects.particles) {
            const double progress=clamp01(p.life/p.maxLife),radius=std::max(1.0,std::round(p.radius*(0.35+progress)));
            const auto c=hsv(p.hue+(1-progress)*0.18);
            check(SDL_SetTextureColorMod(particle_.get(),c.r,c.g,c.b)==0,"Partikkelin väri");
            check(SDL_SetTextureAlphaMod(particle_.get(),byte(progress*255))==0,"Partikkelin alpha");
            copy(particle_.get(),p.x-radius*4,p.y-radius*4,radius*8,radius*8);
        }
    }
    void foreground(const Effects& effects) {
        for(const auto& p:effects.pulses) {
            color(hsv(p.hue+p.age*0.8,1,1,byte(p.strength*std::pow(1-clamp01(p.age/p.duration),2))),SDL_BLENDMODE_ADD);
            SDL_RenderFillRect(renderer_,nullptr);
        }
        for(const auto& p:effects.popups) {
            const double t=clamp01(p.age/p.duration);
            const double intro=clamp01(t/(p.level?0.28:0.24));
            const double outro=clamp01((1-t)/(p.level?0.32:0.30));
            const Uint8 alpha=byte(255*std::min(1.0,outro*(p.level?1.6:1.5)));
            double scale=(p.level?0.25:0.18)+(p.level?1.4:1.18)*easeBack(intro);
            scale*=1+std::sin(p.age*(p.level?13:16))*(p.level?0.055:0.045);
            const double angle=std::sin(p.age*(p.level?8:11))*(p.level?7:13)*(p.level?1:1-t);
            const double cy=Height/2.0-(p.level?0:95*easeCubic(t));
            for(int i=p.level?7:4;i>=1;--i) {
                const double ox=p.level?std::sin(i*1.8)*i*1.5:-i*2.5;
                const double oy=p.level?std::cos(i*1.4)*i*1.5:i*1.5;
                const auto c=hsv(p.hue+p.age*0.45+i*(p.level?1.0/7:0.085),1,1,
                    byte(alpha*(p.level?0.035+i*0.008:0.08+i*0.025)));
                text(p.text,p.level?72:58,Width/2+ox,cy+oy,c,true,scale+i*(p.level?0.04:0.035),
                     angle+i*(p.level?1.2:-1.7),true);
            }
            text(p.text,p.level?72:58,Width/2,cy,{255,255,255,alpha},true,scale,angle,true);
            text(p.sub,23,Width/2,cy+58*scale,hsv(p.hue+p.age*0.25,1,1,alpha),true,1,0,true);
        }
    }
    void overlay(const std::string& heading,const std::string& sub,double time) {
        color({0,0,8,175});SDL_RenderFillRect(renderer_,nullptr);
        for(int i=6;i>=1;--i)
            text(heading,62,Width/2,Height/2-25,hsv(time*0.12+i*0.09,1,1,25),true,
                 1+i*0.025,std::sin(time*2+i)*2,true);
        text(heading,62,Width/2,Height/2-25,{255,255,255,255},true,1,0,true);
        text(sub,22,Width/2,Height/2+55,{210,220,255,255},true,1,0,true);
    }
    void gradientLetter(char character,int index,double cx,double cy,double time) {
        auto& glyph=label(144,std::string(1,character));
        const double angle=(index%2? -12.0:12.0)+std::sin(time*0.9+index)*2.5;
        // Varjon maskissa on 4 px pehmennyksen vaatima padding. Sen keskipiste
        // siirretään täsmälleen 4 renderöityä pikseliä oikealle ja alaspäin.
        copy(glyph.shadow.get(),cx+4/pixelScale_-glyph.sw/2,cy+4/pixelScale_-glyph.sh/2,glyph.sw,glyph.sh,angle);
        // Yksi väri per kirjain ei riitä liukuvaan sateenkaareen. Jaetaan
        // glyphin suorakulmio pieniksi kolmioiksi: SDL interpoloi kärkipisteiden
        // värit, ja kirjaimen tekstuuri toimii läpinäkyvänä maskina.
        constexpr int subdivisions=12;
        std::array<SDL_Vertex,(subdivisions+1)*(subdivisions+1)> vertices{};
        static const auto indices=[] {
            std::array<int,subdivisions*subdivisions*6> result{};
            int next=0;
            for(int y=0;y<subdivisions;++y) for(int x=0;x<subdivisions;++x) {
                const int a=y*(subdivisions+1)+x,b=a+1,c=a+subdivisions+1,d=c+1;
                for(int vertex:{a,b,c,b,d,c}) result[next++]=vertex;
            }
            return result;
        }();
        const double radians=-angle*Pi/180,c=std::cos(radians),s=std::sin(radians);
        const double direction=index*1.13+(index%2?-1:1)*time*0.08;
        for(int y=0;y<=subdivisions;++y) for(int x=0;x<=subdivisions;++x) {
            const float u=x/static_cast<float>(subdivisions),v=y/static_cast<float>(subdivisions);
            const double px=(u-0.5)*glyph.w,py=(v-0.5)*glyph.h;
            const double h=index*0.137+time*(0.12+index*0.023)*(index%2?-1:1)
                +u*std::cos(direction)*0.95+v*std::sin(direction)*0.95;
            vertices[y*(subdivisions+1)+x]={{static_cast<float>(originX_+(cx+px*c-py*s)*pixelScale_),
                static_cast<float>(originY_+(cy+px*s+py*c)*pixelScale_)},hsv(h,0.90,1),{u,v}};
        }
        check(SDL_SetTextureColorMod(glyph.text.get(),255,255,255)==0,"Logon tekstuuriväri");
        check(SDL_SetTextureAlphaMod(glyph.text.get(),255)==0,"Logon alpha");
        check(SDL_RenderGeometry(renderer_,glyph.text.get(),vertices.data(),static_cast<int>(vertices.size()),
              indices.data(),static_cast<int>(indices.size()))==0,"Sateenkaarilogon piirto");
    }
    void title(double time,std::int64_t best) {
        const std::string logo="PSYTRIS";
        double width=0;
        for(char letter:logo) width+=label(144,std::string(1,letter)).w+16;
        width-=16;
        double x=(Width-width)/2;
        text("ENTER THE PLASMA",22,Width/2,160,{200,200,210,255},true,1,0,true);
        for(std::size_t i=0;i<logo.size();++i) {
            const double w=label(144,std::string(1,logo[i])).w;
            gradientLetter(logo[i],static_cast<int>(i),x+w/2,345+std::sin(time*1.1+i*0.7)*9,time);
            x+=w+16;
        }
        const Uint8 pulse=byte(195+60*std::sin(time*2.4));
        text("SPACE  —  ALOITA PELI",28,Width/2,570,{255,255,255,pulse},true,1,0,true);
        text("F1  —  OHJEET",22,Width/2,630,{220,220,230,255},true,1,0,true);
        text("ESC  —  LOPETA",18,Width/2,682,{170,170,180,255},true,1,0,true);
        if(best>0) text("HIGH SCORE  "+number(best),22,Width/2,785,hsv(time*0.07,0.65,1),true,1,0,true);
    }
    void instructions(double time) {
        rounded({85,105,790,690},24,{3,3,8,220});
        text("OHJEET",52,Width/2,170,hsv(time*0.07,0.55,1),true,1,0,true);
        const std::array<std::pair<std::string,std::string>,10> rows{{
            {"← / →  tai A / D","Siirrä palikkaa"},{"↓  tai S","Pehmeä pudotus"},
            {"↑ / W / X","Kierrä myötäpäivään"},{"Z","Kierrä vastapäivään"},
            {"SPACE","Pudota heti"},{"C / SHIFT","Pidä / vaihda palikka"},
            {"P / PAUSE","Tauko / jatka"},{"ESC","Lopeta peli"},{"F11","Koko näyttö / ikkuna"},
            {"ENTER","Vahvista ennätyksen nimi"}}};
        for(std::size_t i=0;i<rows.size();++i) {
            text(rows[i].first,20,125,240+i*39,hsv(time*0.03+i*0.07,0.65,1));
            text(rows[i].second,20,440,240+i*39,{230,230,240,255});
        }
        text("Täytä vaakarivejä. 10 riviä nostaa tasoa.",19,Width/2,675,{200,200,215,255},true);
        text("ESC  —  TAKAISIN PSYTRIS-LOGOON",22,Width/2,739,{255,255,255,255},true,1,0,true);
    }
    void highScores(const HighScores& scores,std::int64_t score,std::optional<std::uint64_t> current,
                    const std::string& name,bool editing,bool saveError,double time) {
        color({0,0,8,175});SDL_RenderFillRect(renderer_,nullptr);
        rounded({65,105,830,690},24,{3,4,14,235});
        text("GAME OVER",30,Width/2,65,{235,235,250,255},true,1,0,true);
        text("HIGH SCORES",52,Width/2,160,hsv(time*0.07,0.65,1),true,1,0,true);
        text("PISTEESI  "+number(score),23,Width/2,218,{255,255,255,255},true);
        text("#",18,123,260);text("NIMI",18,205,260);
        text("PISTEET",18,570,270,{190,200,225,255},true);
        text("TASO",18,735,270,{190,200,225,255},true);
        text("RIVIT",18,825,270,{190,200,225,255},true);
        for(std::size_t i=0;i<scores.entries().size();++i) {
            const auto& entry=scores.entries()[i];
            const int y=305+static_cast<int>(i)*35;
            const bool selected=current && entry.id==*current;
            if(selected) rounded({95,y-14,770,33},7,hsv(time*0.10,0.65,0.5,120));
            const auto c=selected?hsv(time*0.08,0.4,1):SDL_Color{220,225,240,255};
            text(std::to_string(i+1),20,130,y,c,true);
            text(selected && editing ? name+((static_cast<int>(time*2)%2)?"_":"") : entry.name,
                 20,205,y-12,c);
            text(number(entry.score),20,570,y,c,true);
            text(std::to_string(entry.level),20,735,y,c,true);
            text(std::to_string(entry.lines),20,825,y,c,true);
        }
        if(scores.entries().empty()) text("Ensimmäinen ennätys odottaa tekijäänsä.",22,Width/2,420,{210,215,235,255},true);
        if(editing) text("KIRJOITA NIMI (A–Z, 0–9) · ENTER VAHVISTAA",19,Width/2,693,hsv(time*0.10,0.5,1),true);
        else text(current?"TULOKSESI PÄÄSI LISTALLE!":"JOKO UUDELLE KIERROKSELLE?",20,Width/2,693,{230,230,245,255},true);
        text("SPACE — UUSI PELI    ESC — ALOITUSRUUTU",20,Width/2,743,{255,255,255,255},true);
        if(saveError) text("Tallennus epäonnistui — tulos on vain tämän istunnon muistissa",16,
                           Width/2,830,{255,150,130,255},true);
    }
};

// Näppäimen pito ei saa riippua käyttöjärjestelmän tekstinsyöttötoistosta.
// Ensimmäinen liike tapahtuu heti, sitten DAS-viive ja tasainen ARR-toisto.
class Input {
    SDL_Scancode horizontal_=SDL_SCANCODE_UNKNOWN;
    double elapsed_=0,softElapsed_=0;
    bool repeated_=false;
public:
    void clear() { horizontal_=SDL_SCANCODE_UNKNOWN;elapsed_=softElapsed_=0;repeated_=false; }
    void start(SDL_Scancode key) {horizontal_=key;elapsed_=0;repeated_=false;}
    void release(SDL_Scancode key) {if(horizontal_==key) {horizontal_=SDL_SCANCODE_UNKNOWN;elapsed_=0;repeated_=false;}}
    void update(Game& game,double dt) {
        if(game.paused || game.gameOver) return;
        const Uint8* keys=SDL_GetKeyboardState(nullptr);
        if(horizontal_!=SDL_SCANCODE_UNKNOWN) {
            if(!keys[horizontal_]) release(horizontal_);
            else {
                elapsed_+=dt;
                if(!repeated_ && elapsed_>=DasDelay) {
                    elapsed_-=DasDelay;repeated_=true;
                    game.move(horizontal_==SDL_SCANCODE_LEFT || horizontal_==SDL_SCANCODE_A?-1:1,0);
                }
                if(repeated_) while(elapsed_>=ArrDelay) {
                    elapsed_-=ArrDelay;
                    game.move(horizontal_==SDL_SCANCODE_LEFT || horizontal_==SDL_SCANCODE_A?-1:1,0);
                }
            }
        }
        if(keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S]) {
            softElapsed_+=dt;
            while(softElapsed_>=SoftDelay) {if(game.move(0,1)) ++game.score;softElapsed_-=SoftDelay;}
        } else softElapsed_=0;
    }
};

struct Options {
    int frames=0,fps=DefaultFPS;
    bool mute=false,benchmark=false,demo=false;
    bool testUI=false;
    double effectTime=0;
    Resolution resolution;
    std::filesystem::path font,assets,screenshot,scores;
};
bool toggleFullscreen(SDL_Window* window,bool& fullscreen,SDL_Rect& savedWindow) {
    if(fullscreen) {
        if(SDL_SetWindowFullscreen(window,0)!=0) return false;
        SDL_SetWindowDisplayMode(window,nullptr);
        SDL_SetWindowSize(window,savedWindow.w,savedWindow.h);
        SDL_SetWindowPosition(window,savedWindow.x,savedWindow.y);
        fullscreen=false;return true;
    }
    const int display=SDL_GetWindowDisplayIndex(window);
    if(display<0) return false;
    SDL_DisplayMode best{};
    if(SDL_GetDesktopDisplayMode(display,&best)!=0) return false;
    for(int i=0;i<SDL_GetNumDisplayModes(display);++i) {
        SDL_DisplayMode mode{};
        if(SDL_GetDisplayMode(display,i,&mode)!=0) continue;
        const auto area=static_cast<std::int64_t>(mode.w)*mode.h;
        const auto bestArea=static_cast<std::int64_t>(best.w)*best.h;
        if(area>bestArea || (area==bestArea && mode.refresh_rate>best.refresh_rate)) best=mode;
    }
    SDL_GetWindowPosition(window,&savedWindow.x,&savedWindow.y);
    SDL_GetWindowSize(window,&savedWindow.w,&savedWindow.h);
    if(SDL_SetWindowDisplayMode(window,&best)!=0) return false;
    if(SDL_SetWindowFullscreen(window,SDL_WINDOW_FULLSCREEN)!=0) {
        SDL_SetWindowDisplayMode(window,nullptr);return false;
    }
    fullscreen=true;return true;
}
Options options(int argc,char** argv) {
    Options result;
    for(int i=1;i<argc;++i) {
        const std::string arg=argv[i];
        if(arg=="--mute") result.mute=true;
        else if(arg=="--benchmark") {result.benchmark=true;result.mute=true;}
        else if(arg=="--demo") result.demo=true;
        else if(arg=="--test-ui") result.testUI=true;
        else if((arg=="--frames" || arg=="--fps" || arg=="--font" || arg=="--assets" || arg=="--screenshot"
                 || arg=="--scores" || arg=="--effect-time" || arg=="--resolution") && i+1<argc) {
            const std::string value=argv[++i];
            if(arg=="--frames") {result.frames=std::stoi(value);if(result.frames<=0) throw std::runtime_error("--frames > 0");}
            else if(arg=="--fps") {result.fps=std::stoi(value);if(result.fps<=0 || result.fps>1000) throw std::runtime_error("--fps 1–1000");}
            else if(arg=="--font") result.font=value;
            else if(arg=="--assets") result.assets=value;
            else if(arg=="--scores") result.scores=value;
            else if(arg=="--resolution") result.resolution=parseResolution(value);
            else if(arg=="--effect-time") {result.effectTime=std::stod(value);
                if(!std::isfinite(result.effectTime) || result.effectTime<0) throw std::runtime_error("--effect-time >= 0");}
            else result.screenshot=value;
        } else throw std::runtime_error("Käyttö: psytris [--frames N] [--fps N] [--mute] [--benchmark] [--demo] "
                "[--resolution LEVEYSxKORKEUS] [--font TIEDOSTO] [--assets HAKEMISTO] [--scores TIEDOSTO] [--effect-time S] [--screenshot KUVA.bmp]");
    }
    if(result.benchmark && !result.frames) result.frames=600;
    if(!result.screenshot.empty() && !result.frames) result.frames=1;
    if(result.testUI && result.scores.empty()) throw std::runtime_error("--test-ui tarvitsee erillisen --scores TIEDOSTO -polun");
    return result;
}
std::filesystem::path findFont(const std::filesystem::path& explicitPath) {
    if(!explicitPath.empty()) return explicitPath;
    const std::array<std::filesystem::path,5> candidates{
        "/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
        "/usr/share/fonts/liberation/LiberationMono-Bold.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationMono-Bold.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf"};
    for(const auto& path:candidates) if(std::filesystem::exists(path)) return path;
    throw std::runtime_error("Fonttia ei löytynyt. Anna polku: --font /polku/fontti.ttf");
}
void screenshot(SDL_Renderer* renderer,const std::filesystem::path& path) {
    int width=0,height=0;
    if(auto* target=SDL_GetRenderTarget(renderer))
        check(SDL_QueryTexture(target,nullptr,nullptr,&width,&height)==0,"Kuvakaappauksen koko");
    else check(SDL_GetRendererOutputSize(renderer,&width,&height)==0,"Kuvakaappauksen koko");
    Surface image(SDL_CreateRGBSurfaceWithFormat(0,width,height,32,SDL_PIXELFORMAT_ARGB8888),SDL_FreeSurface);
    check(image!=nullptr,"Kuvakaappauksen pinta");
    check(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,image->pixels,image->pitch)==0,"Kuvakaappaus");
    check(SDL_SaveBMP(image.get(),path.string().c_str())==0,"Kuvakaappauksen tallennus");
}
void demo(Game& game,int frame) {
    // Toistettava esittelytila: neljä riviä, tasonnousu ja myöhemmin pelin
    // päättyminen. Oikea hardDrop/hold/rotate-logiikka käsittelee palikat.
    const int stage=frame%480;
    if(stage==0) {
        game.reset();game.lines=6;
        for(int y=Rows-4;y<Rows;++y) for(int x=0;x<Cols;++x) {
            game.board[y][x]=x==5?'\0':Kinds[x%7];game.boardColours[y][x]=randomReal(0,1);
            game.boardBrightness[y][x]=randomReal(0.45,1);
        }
        game.current=Piece{'I',3,0,1,randomReal(0,1),randomReal(0.45,1)};
    }
    if(stage==30) game.hardDrop();
    if(stage==180) {game.hold();game.rotate(1);game.move(-1,0);}
    if(stage==210 || stage==250 || stage==290) game.hardDrop();
    if(stage==360) game.triggerGameOver();
}
enum class Screen { Title, Help, Playing, HighScores };

std::optional<SDL_Event> testUIEvents(int frame,Screen screen,Game& game,const HighScores& scores,SDL_Window* window) {
    const auto expect=[&](bool condition,const char* message) {
        if(!condition) throw std::runtime_error(std::string("UI-testi: ")+message);
    };
    if(frame==0) SDL_SetWindowSize(window,1280,720);
    if(frame==10) expect((SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN)!=0,"F11 ei siirtynyt fullscreeniin");
    if(frame==12) {
        expect((SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN)==0,"F11 ei palannut ikkunatilaan");
        int w=0,h=0;SDL_GetWindowSize(window,&w,&h);
        expect(w==1280 && h==720,"Ikkunan koko ei palautunut fullscreenin jälkeen");
    }
    if(frame==3) expect(screen==Screen::Help,"F1 ei avannut ohjeita");
    if(frame==5 || frame==21) expect(screen==Screen::Title,"Esc ei palauttanut aloitusruutuun");
    if(frame==7 || frame==23) expect(screen==Screen::Playing,"Space ei aloittanut peliä");
    if(frame==15) expect(screen==Screen::HighScores,"Pelin loppu ei avannut pistelistaa");
    if(frame==19) {
        HighScores reloaded(scores.path());std::string error;
        expect(reloaded.load(error),"Pistetiedoston uudelleenluku epäonnistui");
        expect(!reloaded.entries().empty() && reloaded.entries().front().name=="TEST"
            && reloaded.entries().front().score==game.score,"Nimi tai tulos ei tallentunut");
    }
    if(frame==25 || frame==29) expect(game.paused,"Tauko ei aktivoitunut");
    if(frame==27 || frame==31) expect(!game.paused,"Tauko ei päättynyt");
    SDL_Event event{};
    if(frame==14) {
        game.score=(scores.entries().empty()?0:scores.entries().front().score)+1000;
        game.triggerGameOver();return std::nullopt;
    }
    if(frame==16) {event.type=SDL_TEXTINPUT;SDL_strlcpy(event.text.text,"TEST",sizeof(event.text.text));}
    else if(frame==28) {event.type=SDL_WINDOWEVENT;event.window.event=SDL_WINDOWEVENT_FOCUS_LOST;}
    else {
        SDL_Keycode key=SDLK_UNKNOWN;
        switch(frame) {
        case 2:key=SDLK_F1;break;
        case 4:case 20:case 32:key=SDLK_ESCAPE;break;
        case 26:key=SDLK_PAUSE;break;
        case 6:case 12:case 22:key=SDLK_SPACE;break;
        case 8:key=SDLK_c;break;case 10:key=SDLK_z;break;
        case 9:case 11:key=SDLK_F11;break;
        case 18:key=SDLK_RETURN;break;case 24:case 30:key=SDLK_p;break;
        default:return std::nullopt;
        }
        // Dummy-ajurissa ei ole fyysistä näppäimistöä. Testi antaa
        // tarvitsemansa scancoden suoraan eikä kysele laitekarttaa.
        event.type=SDL_KEYDOWN;event.key.keysym.sym=key;
        if(key>=SDLK_a && key<=SDLK_z)
            event.key.keysym.scancode=static_cast<SDL_Scancode>(SDL_SCANCODE_A+key-SDLK_a);
        else if(key==SDLK_SPACE) event.key.keysym.scancode=SDL_SCANCODE_SPACE;
    }
    // Synteettinen tapahtuma menee samaan käsittelijään kuin oikea näppäin.
    // Sitä ei työnnetä laiteajuriin: SDL2-compat:n dummy-ajuri ei tue kaikkia
    // keinotekoisia tekstinsyöttötapahtumia ilman fyysistä syöttölaitetta.
    return event;
}
} // namespace

int main(int argc,char** argv) {
    try {
        const auto config=options(argc,argv);
        Libraries libraries;
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY,"linear");
        Window window(SDL_CreateWindow("PSYTRIS — C++ / SDL2",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                      config.resolution.width?config.resolution.width:Width,
                      config.resolution.height?config.resolution.height:Height,
                      SDL_WINDOW_SHOWN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_ALLOW_HIGHDPI),SDL_DestroyWindow);
        check(window!=nullptr,"Ikkunan luonti");
        Renderer renderer(SDL_CreateRenderer(window.get(),-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_TARGETTEXTURE),SDL_DestroyRenderer);
        if(!renderer) renderer.reset(SDL_CreateRenderer(window.get(),-1,SDL_RENDERER_SOFTWARE|SDL_RENDERER_TARGETTEXTURE));
        check(renderer!=nullptr,"Piirtäjän luonti");
        // Pelin säännöt käyttävät 960x900-koordinaatteja. Painter muuntaa ne
        // suoraan renderöintipikseleiksi: fontteja ja palikoita ei enää
        // suurenneta valmiista matalan resoluution välikuvasta.
        int outputWidth=0,outputHeight=0;
        check(SDL_GetRendererOutputSize(renderer.get(),&outputWidth,&outputHeight)==0,"Näytön pikselikoko");
        if(config.resolution.width) {outputWidth=config.resolution.width;outputHeight=config.resolution.height;}
        auto canvas=makeTexture(renderer.get(),outputWidth,outputHeight,SDL_TEXTUREACCESS_TARGET);
        check(SDL_SetTextureBlendMode(canvas.get(),SDL_BLENDMODE_NONE)==0,"Pelipinnan sekoitus");
        std::unique_ptr<char,decltype(&SDL_free)> base(SDL_GetBasePath(),SDL_free);
        const auto assetDir=config.assets.empty() ? (base?std::filesystem::path(base.get()):std::filesystem::current_path())/"assets" : config.assets;
        Audio audio(assetDir,!config.mute);
        Plasma plasma(renderer.get());
        plasma.setTime(config.effectTime);
        Painter painter(renderer.get(),findFont(config.font));
        Game game;Effects effects;Input input;
        game.events.clear();
        std::filesystem::path scoresPath=config.scores;
        if(scoresPath.empty()) {
            std::unique_ptr<char,decltype(&SDL_free)> pref(SDL_GetPrefPath("Prometheus","Psytris"),SDL_free);
            check(pref!=nullptr,"Pistetilaston hakemisto");
            scoresPath=std::filesystem::path(pref.get())/"high_scores.txt";
        }
        HighScores scores(scoresPath);
        std::string scoreError,name="PLAYER";
        bool saveError=!scores.load(scoreError),editing=false,replaceName=true;
        if(saveError) std::cerr<<"[HIGH SCORES] "<<scoreError<<'\n';
        std::optional<std::uint64_t> currentScore;
        Screen screen=config.demo?Screen::Playing:Screen::Title;
        SDL_StopTextInput();
        const auto saveScores=[&] {
            if(config.demo) return; // Esittely ei saa muuttaa oikeita ennätyksiä.
            saveError=!scores.save(scoreError);
            if(saveError) std::cerr<<"[HIGH SCORES] "<<scoreError<<'\n';
        };
        const auto commitName=[&] {
            if(editing && currentScore) {scores.rename(*currentScore,name);saveScores();}
            editing=false;SDL_StopTextInput();
        };
        const auto startGame=[&] {
            commitName();game.reset();input.clear();currentScore.reset();screen=Screen::Playing;
        };
        bool running=true,fullscreen=false;
        SDL_Rect savedWindow{};
        int frames=0;
        const double frequency=static_cast<double>(SDL_GetPerformanceFrequency());
        Uint64 previous=SDL_GetPerformanceCounter();
        const Uint64 started=previous;
        double plasmaSeconds=0;
        while(running && (!config.frames || frames<config.frames)) {
            const Uint64 frameStart=SDL_GetPerformanceCounter();
            const double dt=(config.demo || config.testUI) ? 1.0/120 : std::min((frameStart-previous)/frequency,0.05);
            previous=frameStart;
            auto injected=config.testUI?testUIEvents(frames,screen,game,scores,window.get()):std::nullopt;
            SDL_Event event{};
            while(injected || SDL_PollEvent(&event)) {
                if(injected) {event=*injected;injected.reset();}
                if(event.type==SDL_QUIT) {running=false;continue;}
                if(event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                    if(screen==Screen::Playing && !game.gameOver) game.paused=true;
                    input.clear();
                }
                if(event.type==SDL_TEXTINPUT && screen==Screen::HighScores && editing) {
                    for(const unsigned char c:std::string(event.text.text)) {
                        if(!((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='-' || c=='_')) continue;
                        if(replaceName) {name.clear();replaceName=false;}
                        if(name.size()<12) name+=static_cast<char>(c);
                    }
                    continue;
                }
                if(event.type==SDL_KEYUP) input.release(event.key.keysym.scancode);
                if(event.type!=SDL_KEYDOWN || event.key.repeat) continue;
                const auto key=event.key.keysym.sym;
                if(key==SDLK_F11) {
                    if(!toggleFullscreen(window.get(),fullscreen,savedWindow)) std::cerr<<"Koko näyttö: "<<SDL_GetError()<<'\n';
                } else if(screen==Screen::Title) {
                    if(key==SDLK_SPACE) startGame();
                    else if(key==SDLK_F1) screen=Screen::Help;
                    else if(key==SDLK_ESCAPE) running=false;
                } else if(screen==Screen::Help) {
                    if(key==SDLK_ESCAPE) screen=Screen::Title;
                } else if(screen==Screen::HighScores) {
                    if(key==SDLK_RETURN || key==SDLK_KP_ENTER) commitName();
                    else if(key==SDLK_ESCAPE) {commitName();input.clear();screen=Screen::Title;}
                    else if(key==SDLK_SPACE || (key==SDLK_r && !editing)) startGame();
                    else if(key==SDLK_F1) {commitName();screen=Screen::Help;}
                    else if(key==SDLK_BACKSPACE && editing) {
                        if(replaceName) {name.clear();replaceName=false;}
                        else if(!name.empty()) name.pop_back();
                    }
                } else if(key==SDLK_ESCAPE) {running=false;}
                else if(key==SDLK_p || key==SDLK_PAUSE) {game.paused=!game.paused;input.clear();}
                else if(!game.paused) {
                    if(key==SDLK_LEFT || key==SDLK_a || key==SDLK_RIGHT || key==SDLK_d) {
                        game.move(key==SDLK_LEFT || key==SDLK_a?-1:1,0);input.start(event.key.keysym.scancode);
                    } else if(key==SDLK_DOWN || key==SDLK_s) {if(game.move(0,1)) ++game.score;}
                    else if(key==SDLK_UP || key==SDLK_w || key==SDLK_x) game.rotate(1);
                    else if(key==SDLK_z) game.rotate(-1);
                    else if(key==SDLK_SPACE) game.hardDrop();
                    else if(key==SDLK_c || key==SDLK_LSHIFT || key==SDLK_RSHIFT) game.hold();
                }
            }
            if(!running) {commitName();break;}
            if(config.demo) {
                if(frames%480==0) {commitName();screen=Screen::Playing;currentScore.reset();}
                demo(game,frames);
            }
            plasma.update(dt);effects.update(dt);
            if(screen==Screen::Playing) {input.update(game,dt);game.update(dt);effects.receive(game,audio);}
            if(screen==Screen::Playing && game.gameOver) {
                screen=Screen::HighScores;input.clear();
                currentScore=scores.add(game.score,game.level,game.lines);
                if(currentScore) {
                    name="PLAYER";replaceName=true;editing=!config.demo;
                    saveScores();
                    if(editing) SDL_StartTextInput();
                }
            }
            int nativeWidth=0,nativeHeight=0;
            check(SDL_GetRendererOutputSize(renderer.get(),&nativeWidth,&nativeHeight)==0,"Näytön pikselikoko");
            if(nativeWidth<=0 || nativeHeight<=0) {SDL_Delay(10);continue;}
            const int renderWidth=config.resolution.width?config.resolution.width:nativeWidth;
            const int renderHeight=config.resolution.height?config.resolution.height:nativeHeight;
            if(renderWidth!=outputWidth || renderHeight!=outputHeight) {
                canvas=makeTexture(renderer.get(),renderWidth,renderHeight,SDL_TEXTUREACCESS_TARGET);
                check(SDL_SetTextureBlendMode(canvas.get(),SDL_BLENDMODE_NONE)==0,"Pelipinnan sekoitus");
                outputWidth=renderWidth;outputHeight=renderHeight;
            }
            painter.setResolution(outputWidth,outputHeight);
            plasma.resize(renderer.get(),outputWidth,outputHeight);
            check(SDL_SetRenderTarget(renderer.get(),canvas.get())==0,"Pelipinnan valinta");
            const Uint64 plasmaStart=SDL_GetPerformanceCounter();
            const bool menu=screen==Screen::Title || screen==Screen::Help;
            plasma.draw(renderer.get(),game.level,menu);
            plasmaSeconds+=(SDL_GetPerformanceCounter()-plasmaStart)/frequency;
            if(screen==Screen::Title) painter.title(plasma.time(),scores.entries().empty()?0:scores.entries().front().score);
            else if(screen==Screen::Help) painter.instructions(plasma.time());
            else {
            painter.boardFrame(plasma.time());
            const double clear=clamp01(game.clearElapsed/ClearDelay);
            for(int y=Hidden;y<Rows;++y) for(int x=0;x<Cols;++x)
                if(game.board[y][x]) painter.block(x,y,game.board[y][x],false,
                    std::find(game.clearing.begin(),game.clearing.end(),y)!=game.clearing.end()?clear:-1,game.boardColours[y][x],game.boardBrightness[y][x]);
            if(game.clearing.empty() && !game.gameOver) {
                const int ghost=game.ghostY();
                for(auto [x,y]:game.current.cells()) painter.block(game.current.x+x,ghost+y,game.current.kind,true,-1,game.current.colourHue);
                for(auto [x,y]:game.current.cells()) painter.block(game.current.x+x,game.current.y+y,game.current.kind,false,-1,game.current.colourHue,game.current.colourBrightness);
            }
            painter.particles(effects);painter.ui(game,plasma.time());painter.foreground(effects);
            if(screen==Screen::HighScores) painter.highScores(scores,game.score,currentScore,name,editing,saveError,plasma.time());
            else if(game.paused) painter.overlay("PAUSED","P or Pause/Break to continue",plasma.time());
            }
            if(!config.screenshot.empty() && config.frames && frames==config.frames-1) screenshot(renderer.get(),config.screenshot);
            check(SDL_SetRenderTarget(renderer.get(),nullptr)==0,"Ikkunan valinta");
            check(SDL_SetRenderDrawColor(renderer.get(),0,0,0,255)==0,"Ikkunan taustaväri");
            check(SDL_RenderClear(renderer.get())==0,"Ikkunan tyhjennys");
            const auto offset=screen==Screen::Playing?effects.offset():SDL_Point{0,0};
            const auto present=fitPresentation(nativeWidth,nativeHeight,outputWidth,outputHeight);
            SDL_Rect destination{present.x+offset.x,present.y+offset.y,present.width,present.height};
            check(SDL_RenderCopy(renderer.get(),canvas.get(),nullptr,&destination)==0,"Pelipinnan piirto");
            SDL_RenderPresent(renderer.get());
            ++frames;
            if(!config.benchmark) {
                const double remaining=1.0/config.fps-(SDL_GetPerformanceCounter()-frameStart)/frequency;
                if(remaining>0) SDL_Delay(static_cast<Uint32>(std::ceil(remaining*1000)));
            }
        }
        commitName();
        if(config.testUI && config.frames>32) {
            if(frames!=32) throw std::runtime_error("UI-testi: Esc ei lopettanut peliä");
            std::cout<<"UI transitions, name entry, persistence, P/Pause and Esc quit checks passed\n";
        }
        if(config.benchmark && frames>0) {
            const double seconds=(SDL_GetPerformanceCounter()-started)/frequency;
            std::cout<<frames<<" frames, "<<std::fixed<<std::setprecision(2)<<frames/seconds
                     <<" FPS, frame "<<seconds*1000/frames<<" ms, plasma "<<plasmaSeconds*1000/frames<<" ms/frame\n";
        }
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"Virhe: "<<error.what()<<'\n';return 1;
    }
}
