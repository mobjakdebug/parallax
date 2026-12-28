// Write the dense three-piece tables. This program uses the runtime solvers
// and builds without the data it generates.
#include "kpk.hpp"
#include "matebase.hpp"
#include "threeformat.hpp"
#include "symmetry.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) try {
    if (argc != 2) {
        std::cerr << "usage: generate-three output\n";
        return 1;
    }
    using namespace parallax;
    endgame::ThreeData data{};
    for (Color side : {White,Black}) for (int k = 0; k < 64; ++k) for (int w = 0; w < 64; ++w) {
        for (int p = 8; p < 56; ++p) if (fileOf(p) < 4)
            data.pawns[data.pawnIndex(p)][side][k][w] = std::uint8_t(kpk::distance(p,k,w,side));
        for (int s = 0; s < 32; ++s) if (fileOf(s) <= rankOf(s)) {
            int orbit = endgame::symmetry(s).index;
            for (Type t : {Rook,Queen})
                data.majors[t == Queen][orbit][side][k][w] = std::uint8_t(1+matebase::distance(t,s,k,w,side));
        }
    }
    data.pawnMates = kpk::buildMates();
    std::ofstream output(argv[1],std::ios::binary);
    output.write(reinterpret_cast<const char*>(&data),sizeof(data));
    output.close();
    if (!output) throw std::runtime_error("cannot save three-piece tables");
    std::cerr << "Native three-piece tables: " << sizeof(data) << " bytes\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
