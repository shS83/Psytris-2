#include "game.hpp"
#include "high_scores.hpp"
#include "visual_math.hpp"

#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace psy;
void require(bool ok,const char* message) {if(!ok) throw std::runtime_error(message);}
void fourRows(Game& game) {
    game.board={};
    for(int y=Rows-4;y<Rows;++y) for(int x=0;x<Cols;++x) game.board[y][x]=x==5?'\0':'J';
    game.current=Piece{'I',3,Rows-4,1};
    game.lockPiece();
}
void testBags() {
    SevenBag bag(1234);
    for(int round=0;round<20;++round) {
        std::set<char> kinds;
        for(int i=0;i<7;++i) kinds.insert(bag.pop());
        require(kinds.size()==7,"Bag must contain all seven kinds exactly once");
    }
    const auto preview=bag.preview();
    for(char kind:preview) require(kind==bag.pop(),"Preview must agree with following pieces");
}
void testRotation() {
    Game game(1);game.current=Piece{'T'};
    game.rotate(-1);require(game.current.rotation==3,"Counterclockwise must wrap to 3");
    for(int i=0;i<3;++i) game.rotate(-1);
    require(game.current.rotation==0,"Four rotations must restore orientation");
    game.current=Piece{'I',-2,4,1};
    require(game.valid(game.current),"Vertical I should fit next to left wall");
    game.rotate(1);
    require(game.current.rotation==2 && game.current.x==0,"Wall kick should move I two cells right");
    require(!game.valid(game.current,-1),"Collision must reject left boundary");
    game.current=Piece{'O',3,Rows-2,0};
    require(!game.valid(game.current,0,1),"Collision must reject floor");
}
void testDropAndHold() {
    Game game(2);game.current=Piece{'O'};
    require(game.ghostY()==Rows-2,"O ghost must land at floor");
    const char original=game.current.kind;
    game.hold();require(game.held==original && !game.canHold,"Hold must store and consume allowance");
    const char replacement=game.current.kind;
    game.hold();require(game.current.kind==replacement,"Second hold must do nothing");
    game.hardDrop();require(game.canHold,"Locking must enable hold for next piece");
    require(game.score>0,"Hard drop must award distance points");
    int occupied=0;
    for(const auto& row:game.board) for(char c:row) if(c) ++occupied;
    require(occupied==4,"Hard drop must write exactly four cells");
    game.hold();require(game.current.kind==original,"Next hold must retrieve stored piece");
}
void testClearScoring() {
    Game game(3);game.events.clear();fourRows(game);
    require(game.clearing.size()==4 && game.score==800 && game.lines==4,"Four rows must score 800");
    require(game.backToBack && game.combo==1,"First four-line clear must start streak");
    const auto frozen=game.current;
    game.hardDrop();require(game.current.y==frozen.y,"Drop must be blocked during clear animation");
    game.update(ClearDelay-0.001);require(game.clearing.size()==4,"Clear delay must be respected");
    game.update(0.002);require(game.clearing.empty(),"Rows must clear after animation");
    for(const auto& row:game.board) for(char c:row) require(c==0,"Cleared board must be empty");
    fourRows(game);
    require(game.score==2050,"Second four-line clear: 800 + 400 B2B + 50 combo");
    game.finishClear();
    // Pudotetaan yksittäinen rivi: samalla siirrytään kymmenenteen riviin.
    game.lines=9;game.level=1;game.combo=0;
    game.board={};game.board[Rows-2][0]='T';
    for(int x=0;x<Cols;++x) game.board[Rows-1][x]=x<4?'\0':'J';
    game.current=Piece{'I',0,Rows-2,0};game.lockPiece();
    require(game.level==2 && game.lines==10,"Tenth line must advance level");
    require(!game.backToBack,"Single clear must end four-line streak");
    const auto event=std::find_if(game.events.begin(),game.events.end(),[](const Event& e){return e.type==EventType::LevelUp;});
    require(event!=game.events.end(),"Level transition must emit event");
    game.finishClear();require(game.board[Rows-1][0]=='T',"Remaining blocks must shift down");
}
void testPauseLockAndGameOver() {
    Game game(4);game.current=Piece{'O',3,Rows-2,0};
    game.paused=true;game.update(10);game.hardDrop();game.hold();game.rotate(1);
    require(game.lockElapsed==0 && game.score==0 && game.held==0,"Pause must freeze gameplay");
    game.paused=false;game.update(LockDelay-0.01);
    require(game.board[Rows-1][4]==0,"Piece must not lock early");
    game.update(0.02);require(game.board[Rows-1][4]=='O',"Piece must lock after delay");
    game.board={};for(int x=0;x<Cols;++x) game.board[0][x]='J';
    game.spawn();require(game.gameOver,"Blocked spawn must end game");
    game.reset();require(!game.gameOver && game.score==0 && game.level==1,"Restart must clear state");
    game.current=Piece{'O',3,-1,0};game.lockPiece();
    require(game.gameOver && game.board[0][4]==0,"Above-board lock must not write partial piece");
}
void testLongPlay() {
    std::mt19937 random(2026);
    Game game(10);
    for(int step=0;step<20000;++step) {
        if(game.gameOver) game=Game(static_cast<std::uint32_t>(step));
        const auto scoreBefore=game.score;
        switch(random()%8) {
        case 0:game.move(-1,0);break;
        case 1:game.move(1,0);break;
        case 2:game.rotate(1);break;
        case 3:game.rotate(-1);break;
        case 4:game.hold();break;
        case 5:game.hardDrop();break;
        case 6:game.move(0,1);break;
        default:break;
        }
        game.update(0.05);
        require(game.score>=scoreBefore,"Score must never decrease during a game");
        require(game.clearing.size()<=4,"At most four lines can clear at once");
        if(game.clearing.empty() && !game.gameOver) require(game.valid(game.current),"Active piece must remain valid");
        for(const auto& row:game.board) for(char c:row)
            require(!c || std::find(Kinds.begin(),Kinds.end(),c)!=Kinds.end(),"Board must contain only piece kinds");
        game.events.clear();
    }
}
void testHighScores() {
    struct TempDirectory {
        std::filesystem::path path;
        TempDirectory() {
            for(int attempt=0;attempt<100;++attempt) {
                path=std::filesystem::temp_directory_path()/("psytris-scores-test-"+std::to_string(std::random_device{}()));
                if(std::filesystem::create_directory(path)) return;
            }
            throw std::runtime_error("Could not create test directory");
        }
        ~TempDirectory() {std::error_code error;std::filesystem::remove_all(path,error);}
    } directory;
    const auto path=directory.path/"nested"/"scores.txt";
    HighScores scores(path);std::string error;
    require(scores.load(error) && scores.entries().empty(),"Missing scores must be an empty list");
    require(!scores.add(0,1,0),"Zero score must not enter leaderboard");
    for(int i=1;i<=15;++i) require(scores.add(i*100,1,0).has_value(),"Increasing score must qualify");
    require(scores.entries().size()==10 && scores.entries().front().score==1500
        && scores.entries().back().score==600,"Leaderboard must keep descending top ten");
    require(!scores.add(600,1,0) && !scores.add(599,1,0),"Tied last place must preserve existing result");
    const auto id=scores.add(1500,2,10);
    require(id.has_value() && scores.entries()[1].id==*id,"Equal scores must retain chronological order");
    scores.rename(*id,"test\n123!");
    require(scores.entries()[1].name=="TEST123","Names must be normalized and safe to serialize");
    require(scores.save(error),"Scores must save into a new subdirectory");
    HighScores loaded(path);
    require(loaded.load(error) && loaded.entries().size()==10,"Scores must survive reload");
    require(loaded.entries()[1].name=="TEST123" && loaded.entries()[1].level==2
        && loaded.entries()[1].lines==10,"Name and statistics must survive reload");
    loaded.rename(*id,"UPDATED");require(loaded.save(error),"Atomic save must replace existing file");
    require(scores.load(error) && scores.entries()[1].name=="UPDATED","Updated name must persist");
    {
        std::ofstream file(path,std::ios::app);
        file<<"broken row\n999 -1 1 0 \"INVALID\"\n998 2500 1 -1 \"INVALID\"\n";
    }
    require(loaded.load(error) && loaded.entries().size()==10,"Malformed rows must not break valid scores");
    const auto blocked=directory.path/"not-a-directory";
    {std::ofstream file(blocked);file<<"occupied";}
    HighScores unwritable(blocked/"scores.txt");
    require(!unwritable.save(error) && !error.empty(),"Save errors must be reported");
}
void testPinch() {
    for(double time:{0.0,11.0,12.0,23.0,31.0,32.0})
        require(pinchEnvelope(time)==0,"Pinch must leave quiet intervals");
    require(pinchEnvelope(13)>0 && pinchEnvelope(13)<1,"Pinch must fade in");
    require(pinchEnvelope(18)==1 && pinchEnvelope(21)>0 && pinchEnvelope(21)<1,"Pinch must hold and fade out");
    constexpr double pi=3.14159265358979323846;
    for(int i=0;i<12;++i) {
        const double angle=i*2*pi/12,x=std::cos(angle),y=std::sin(angle);
        const auto untouched=pinchPoint(x,y,1,std::cos(angle*12),std::sin(angle*12),0,1,0);
        require(std::abs(untouched.x-x)<1e-12 && std::abs(untouched.y-y)<1e-12,"No pinch must preserve coordinates");
        const auto spoke=pinchPoint(x,y,1,std::cos(angle*12),std::sin(angle*12),1,1,0);
        require(std::abs(spoke.radius-0.72)<1e-12,"All twelve spokes must have equal restrained pull");
    }
    for(int i=0;i<1000;++i) {
        const double time=i*0.1,amount=pinchEnvelope(time);
        require(amount>=0 && amount<=1,"Pinch envelope must stay bounded");
        const auto p=pinchPoint(0,0,0,1,0,amount,std::cos(time),std::sin(time));
        require(std::isfinite(p.x) && std::isfinite(p.y) && p.radius==0,"Plasma center must stay finite");
    }
}
void testTunnelAndPresentation() {
    const auto resolution=parseResolution("2560x1440");
    require(resolution.width==2560 && resolution.height==1440,"Resolution must parse exact width and height");
    require(parseResolution("1920X1080").height==1080,"Resolution must accept capital X");
    for(const std::string invalid:{"1920", "1920x", "x1080", "1920x1080junk", "0x1080", "-1x900", "9999999999999x900"}) {
        bool rejected=false;try{parseResolution(invalid);}catch(const std::exception&){rejected=true;}
        require(rejected,"Malformed or excessive resolution must be rejected");
    }
    for(int cycle=0;cycle<18;++cycle) {
        const auto quiet=tunnelPhase(cycle*36.0+5);
        const auto enter=tunnelPhase(cycle*36.0+17.5);
        const auto full=tunnelPhase(cycle*36.0+23);
        const auto leave=tunnelPhase(cycle*36.0+28.5);
        require(quiet.mix==0 && full.mix==1,"Tunnel must have quiet and full intervals");
        require(std::abs(enter.mix-0.5)<1e-12 && std::abs(leave.mix-0.5)<1e-12,"Tunnel must crossfade symmetrically");
        require(full.palette==cycle%9 && full.direction==(cycle%2?-1:1),"Palettes and travel directions must vary");
        const auto boundary=tunnelPhase((cycle+1)*36.0);
        require(boundary.mix==0,"Palette changes must occur while tunnel is invisible");
    }
    const auto widescreen=fitPresentation(3840,2160,960,900);
    require(widescreen.width==2304 && widescreen.height==2160 && widescreen.x==768 && widescreen.y==0,
            "4K must center the game without stretching it");
    const auto window=fitPresentation(960,900,960,900);
    require(window.x==0 && window.y==0 && window.width==960 && window.height==900,"Default window must match design");
    const auto portrait=fitPresentation(1080,1920,960,900);
    require(portrait.x==0 && portrait.y>=0 && portrait.width==1080 && portrait.height<=1920,"Portrait display must fit game");
}
void testPieceColours() {
    SevenBag bag(2026);
    const auto preview=bag.previewPieces();
    for(const auto& next:preview) {
        const auto actual=bag.popPiece();
        require(next.kind==actual.kind && next.colourHue==actual.colourHue
            && next.colourBrightness==actual.colourBrightness,"Preview must retain exact piece colour and brightness");
        require(actual.colourHue>=0 && actual.colourHue<1,"Random hues must be valid");
    }
    std::array<double,7> previous{};previous.fill(-1);
    double darkest=1,brightest=0;
    for(int i=0;i<100;++i) {
        const auto piece=bag.popPiece();const int kind=kindIndex(piece.kind);
        if(previous[kind]>=0) {
            const double distance=std::abs(previous[kind]-piece.colourHue);
            require(std::min(distance,1-distance)>=0.16,"Repeated shapes must receive visibly distinct hues");
        }
        require(piece.colourBrightness>=0.45 && piece.colourBrightness<=1,"Random brightness must stay bounded");
        darkest=std::min(darkest,piece.colourBrightness);brightest=std::max(brightest,piece.colourBrightness);
        previous[kind]=piece.colourHue;
    }
    require(darkest<0.55 && brightest>0.9,"Random pieces must include dark and bright colours");
    Game game(2026);
    const auto original=game.current;
    game.hold();
    require(game.heldHue==original.colourHue && game.heldBrightness==original.colourBrightness,"Hold must store colour and brightness");
    const auto dropped=game.current;
    const int landing=game.ghostY();
    game.hardDrop();
    for(auto [x,y]:dropped.cells()) {
        require(game.boardColours[landing+y][dropped.x+x]==dropped.colourHue,"Locked cells must keep the piece's colour");
        require(game.boardBrightness[landing+y][dropped.x+x]==dropped.colourBrightness,"Locked cells must keep brightness");
    }
    game.hold();
    require(game.current.kind==original.kind && game.current.colourHue==original.colourHue
        && game.current.colourBrightness==original.colourBrightness,"Retrieving hold must restore colour and brightness");
    game.board={};game.boardColours={};
    game.board[Rows-2][0]='T';game.boardColours[Rows-2][0]=0.123;
    game.boardBrightness[Rows-2][0]=0.67;
    game.clearing={Rows-1};game.finishClear();
    require(game.board[Rows-1][0]=='T' && game.boardColours[Rows-1][0]==0.123,"Line removal must move colours with cells");
    require(game.boardBrightness[Rows-1][0]==0.67,"Line removal must move brightness with cells");
}
}
int main() {
    try {
        testBags();testRotation();testDropAndHold();testClearScoring();testPauseLockAndGameOver();testLongPlay();
        testHighScores();testPinch();
        testTunnelAndPresentation();
        testPieceColours();
        std::cout<<"All game rule tests passed\n";return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
