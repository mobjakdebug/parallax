// Verify every reachable en passant right in KPKP, with both orientations.
// Compare the complete native position to Gaviota, then independently check
// the Bellman equation against each legal successor with a fresh clock.
#include "endgame.hpp"
#include "fourbase.hpp"
#include "fourformat.hpp"
#include "threebase.hpp"
#include <gtb-probe.h>
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace parallax;
namespace {
int reference(const Position& p) {
    const unsigned a[] = {unsigned(p.king(White)),unsigned(first(p.pieces(White,Pawn))),tb_NOSQUARE};
    const unsigned b[] = {unsigned(p.king(Black)),unsigned(first(p.pieces(Black,Pawn))),tb_NOSQUARE};
    const unsigned char men[] = {tb_KING,tb_PAWN,tb_NOPIECE};
    unsigned info = 0, plies = 0;
    if (!tb_probe_hard(p.turn,p.ep,0,a,b,men,men,&info,&plies) || info > tb_BMATE)
        throw std::runtime_error("no Gaviota answer: "+p.fen());
    return !info ? 0 : (info==unsigned(p.turn+1)?1:-1)*(Mate-int(plies));
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("usage: enpassant GAVIOTA");
    auto paths = tbpaths_add(tbpaths_init(),argv[1]);
    tb_init(0,tb_CP4,paths);
    if ((tb_availability()&15)!=15 || !tbcache_init(4u<<20,0)) throw std::runtime_error("Gaviota init");
    unsigned n=0,changes=0,outcomes=0,checks=0,restores=0,moves=0,delayed=0,plies=0;
    for (Color c : {White,Black}) for (int f=0; f<8; ++f) for (int g : {f-1,f+1}) {
        if (g<0 || g>7) continue;
        int a=relative(c,32+f), b=relative(c,32+g), dest=b^8, prev=b^16;
        for (int k=0;k<64;++k) for (int w=0;w<64;++w) {
            if (count(bit(a)|bit(b)|bit(k)|bit(w)|bit(dest)|bit(prev))!=6 || (geo.king[k]&bit(w))) continue;
            if ((geo.pawn[c][a]&bit(w)) || (geo.pawn[~c][prev]&bit(k))) continue;
            Position p;
            auto add=[&](int sq, Color owner, Type pieceType) {
                p.byColor[owner]|=bit(sq);p.byType[pieceType]|=bit(sq);
                p.board[sq]=piece(owner,pieceType);++p.population;
            };
            add(a,c,Pawn);add(k,c,King);add(b,~c,Pawn);add(w,~c,King);p.turn=c;
            int without=four::score(p,0);
            p.ep=dest;
            if (!p.epSources()) throw std::runtime_error("missing EP move "+p.fen());
            p=Position::parse(p.fen());
            int got=four::score(p,0),want=reference(p);
            if (got!=want) throw std::runtime_error(p.fen()+" expected "+std::to_string(want)+" got "+std::to_string(got));
            MoveList legal;p.generate(legal);
            int best=-Infinity;
            auto rank=[&](Move m) {
                const auto q=p.after(m);
                return -(q.population==3 ? three::score(q,1) : four::score(q,1));
            };
            for (Move m:legal) {
                best=std::max(best,rank(m));
                ++moves;
            }
            if (got!=best) throw std::runtime_error("Bellman: "+p.fen());
            int d=four::distance(p);
            if ((d>0)-(d<0)!=(got>0)-(got<0)) throw std::runtime_error("DTZ sign: "+p.fen());
            Game game(p);
            endgame::ProofBudget work;
            std::vector<Move> allowed(legal.begin(),legal.end());
            auto result=four::root(game,allowed,256,true,work);
            if (!result || result->lines.size()!=allowed.size() || result->lines.front().score!=got)
                throw std::runtime_error("root: "+p.fen());
            int previous=Infinity;
            MoveList seen;
            for (const auto& l:result->lines) {
                if (l.pv.empty() || !legal.contains(l.pv[0]) || seen.contains(l.pv[0]) || l.score>previous ||
                    rank(l.pv[0])!=l.score || l.lowerBound) throw std::runtime_error("ranking: "+p.fen());
                seen.add(l.pv[0]);
                previous=l.score;
                if (!l.score) continue;
                Game replay(p);
                for (Move m:l.pv) {
                    if (!replay.outcome().empty() || !replay.pos.legal(m)) throw std::runtime_error("illegal line");
                    replay.push(m);
                    ++plies;
                }
                if (int(l.pv.size())!=Mate-std::abs(l.score) || replay.outcome()!="checkmate")
                    throw std::runtime_error("bad mate: "+replay.pos.fen());
            }
            if (got!=without) {
                ++changes;
                if (got && without>0) ++delayed;
                if ((got>0)-(got<0)!=(without>0)-(without<0)) ++outcomes;
                if (without<0 && !got) ++restores;
            }
            ++n;
            checks+=p.check();
        }
    }
    tbcache_done();tb_done();tbpaths_done(paths);
    std::cout<<"KPKP en passant: "<<n<<" rights, "<<moves<<" children, "<<changes<<" changes, "<<outcomes
        <<" changes of outcome, "<<delayed<<" faster mates, "<<restores<<" saved draws, "<<checks<<" checks, "
        <<plies<<" mating PV plies\n";
} catch (const std::exception& ex) { std::cerr<<ex.what()<<'\n';return 1; }
