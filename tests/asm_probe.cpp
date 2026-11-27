#include <cstddef>
#include <cstdint>

#include "dyn/dyn.h"

namespace {

DYN_METHOD(Add, add);
DYN_METHOD(Get, get);

using CounterTrait = dyn::Trait<Get<int() const noexcept>, Add<int(int) noexcept>>;

DYN_METHOD(EncoderBegin, begin);
DYN_METHOD(EncoderEncode, encode);
DYN_METHOD(EncoderEnd, end);

using EncoderTrait =
    dyn::Trait<EncoderBegin<bool(std::uint64_t)>, EncoderEncode<std::size_t(std::uint64_t, const float *)>, EncoderEnd<int()>>;

} // namespace

extern "C" int dyn_probe_ref_get(dyn::Ref<CounterTrait> r) noexcept { return r.get(); }

extern "C" int dyn_probe_mut_add(dyn::Mut<CounterTrait> m, int delta) noexcept { return m.add(delta); }

extern "C" std::size_t dyn_probe_box_encode(dyn::Box<EncoderTrait> &b, std::uint64_t n, const float *buf) { return b->encode(n, buf); }

extern "C" void dyn_probe_smallbox_call(dyn::SmallBox<dyn::FnOnce<void() noexcept>, 32> &w) noexcept { (*std::move(w))(); }

int main() {
    struct Counter {
        int v = 10;

        int get() const noexcept { return v; }

        int add(int d) noexcept { return v += d; }
    } c;

    const int a = dyn_probe_ref_get(c);
    const int b = dyn_probe_mut_add(c, 5);
    return (a == 10 && b == 15) ? 0 : 1;
}
