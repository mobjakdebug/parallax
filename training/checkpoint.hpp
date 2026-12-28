#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace parallax::training {

// Publish only complete weights. A cancelled run must leave the last good
// checkpoint intact, even when the next epoch was being written to disk.
class AtomicOutput : public std::ofstream {
    std::string name;
    bool published = false;
public:
    explicit AtomicOutput(const std::string& path) : std::ofstream(path+".tmp",std::ios::binary), name(path) {
        if (!*this) throw std::runtime_error("cannot open output: "+path);
    }
    ~AtomicOutput() {
        if (published) return;
        if (is_open()) close();
        std::error_code ignored;
        std::filesystem::remove(name+".tmp",ignored);
    }
    void publish() {
        close();
        if (!*this) throw std::runtime_error("cannot save output: "+name);
        std::filesystem::rename(name+".tmp",name);
        published = true;
    }
};

// Local, versioned restart file. Replaying the deterministic epoch shuffles
// reconstructs the order and random generator without saving millions of
// indices. Both moments and the full-precision model remain lossless.
struct Checkpoint {
    std::string path, description;
    int epoch = 0, last;
    explicit Checkpoint(std::string file, const std::string& kind, int epochs, std::size_t examples,
                        int argc, char** argv) : path(std::move(file)), last(epochs) {
        description = kind+" "+std::to_string(epochs)+" "+std::to_string(examples);
        for (int i = 0; i < argc; ++i) {
            description += ' ';
            description += argv[i];
            description += ':';
            description += std::to_string(std::filesystem::file_size(argv[i]));
        }
    }
    template<class T> void save(int completed, int step, const T& weights, const T& mean, const T& variance) const {
        static_assert(std::is_trivially_copyable_v<T>);
        if (path.empty()) return;
        AtomicOutput out(path);
        out << description << '\n' << sizeof(T) << ' ' << completed << ' ' << step << '\n';
        for (const T* p : {&weights,&mean,&variance}) out.write(reinterpret_cast<const char*>(p),sizeof(T));
        out.publish();
    }
    template<class T> void restore(int& step, T& weights, T& mean, T& variance) {
        static_assert(std::is_trivially_copyable_v<T>);
        if (path.empty() || !std::filesystem::exists(path)) return;
        std::ifstream in(path,std::ios::binary);
        std::size_t size;
        std::string tag;
        if (!std::getline(in,tag) || tag != description || !(in >> size >> epoch >> step) ||
                in.get() != '\n' || size != sizeof(T) || epoch < 1 || epoch > last || step < 1)
            throw std::runtime_error("incompatible checkpoint: "+path);
        for (T* p : {&weights,&mean,&variance}) in.read(reinterpret_cast<char*>(p),sizeof(T));
        if (!in || in.peek() != EOF) throw std::runtime_error("damaged checkpoint: "+path);
    }
};

} // namespace parallax::training
