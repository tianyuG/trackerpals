// MD5, for content hashes (ratings follow a file's contents, not its name) and
// for looking tunes up in HVSC's Songlengths.md5. Public-domain style
// implementation after RFC 1321.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace tp {

class Md5 {
public:
    Md5();
    void update(const void* data, size_t len);
    std::string hex();  // finishes the hash; call once

private:
    void block(const uint8_t* p);
    uint32_t a_, b_, c_, d_;
    uint64_t len_ = 0;
    uint8_t buf_[64];
    size_t used_ = 0;
};

// Hex MD5 of a whole file, or "" if it can't be read.
std::string md5_file(const std::string& path);

}  // namespace tp
