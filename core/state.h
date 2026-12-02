// Save-state serializer: one function per class lists its members, used both ways.
//
//   void Foo::state(StateIO& io) { io(a_); io(b_); io.vec(buf_); }
//
// Saving appends to a byte vector; loading reads them back in the same order (and fails cleanly
// if the data ends early). Only plain data goes through operator() (checked at compile time).
#pragma once

#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <type_traits>
#include <vector>

namespace osca {

class StateIO {
public:
    static StateIO saver(std::vector<uint8_t>& out) { return StateIO(&out, nullptr, 0); }
    static StateIO loader(const std::vector<uint8_t>& in, size_t offset = 0) { return StateIO(nullptr, &in, offset); }

    bool loading() const { return in_ != nullptr; }
    bool ok() const { return ok_; }
    size_t position() const { return pos_; }

    void bytes(void* p, size_t n) {
        if (out_) {
            const auto* b = static_cast<const uint8_t*>(p);
            out_->insert(out_->end(), b, b + n);
        } else if (ok_ && pos_ + n <= in_->size()) {
            std::memcpy(p, in_->data() + pos_, n);
            pos_ += n;
        } else {
            ok_ = false;
        }
    }

    template <class T>
    void operator()(T& v) {
        static_assert(std::is_trivially_copyable<T>::value, "plain data only");
        bytes(&v, sizeof(T));
    }

    template <class T>
    void vec(std::vector<T>& v) {
        static_assert(std::is_trivially_copyable<T>::value, "plain data only");
        uint64_t n = v.size();
        (*this)(n);
        if (loading()) {
            if (!ok_ || n > (in_->size() - pos_) / (sizeof(T) ? sizeof(T) : 1)) {
                ok_ = false;
                return;
            }
            v.resize(static_cast<size_t>(n));
        }
        if (n) bytes(v.data(), static_cast<size_t>(n) * sizeof(T));
    }

    void deq(std::deque<uint8_t>& d) {
        std::vector<uint8_t> v(d.begin(), d.end());
        vec(v);
        if (loading() && ok_) d.assign(v.begin(), v.end());
    }

    void str(std::string& s) {
        std::vector<char> v(s.begin(), s.end());
        vec(v);
        if (loading() && ok_) s.assign(v.begin(), v.end());
    }

private:
    StateIO(std::vector<uint8_t>* out, const std::vector<uint8_t>* in, size_t pos) : out_(out), in_(in), pos_(pos) {}
    std::vector<uint8_t>* out_;
    const std::vector<uint8_t>* in_;
    size_t pos_;
    bool ok_ = true;
};

}  // namespace osca
