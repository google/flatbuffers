#include "benchmarks/cpp/flatbuffers/fb_bench.h"

#include <cstdint>
#include <memory>

#include "benchmarks/cpp/bench.h"
#include "flatbuffers/flatbuffers.h"
#include "generated/bench_generated.h"

using namespace flatbuffers;
using namespace benchmarks_flatbuffers;

namespace {

struct FlatBufferBench : Bench {
  explicit FlatBufferBench(int64_t initial_size, Allocator* allocator,
                           bool use_bounded)
      : fbb(initial_size, allocator, false), use_bounded_(use_bounded) {}

  uint8_t* Encode(void*, int64_t& len) override {
    fbb.Clear();

    const int kVectorLength = 3;
    Offset<FooBar> vec[kVectorLength];

    for (int i = 0; i < kVectorLength; ++i) {
      Foo foo(0xABADCAFEABADCAFE + i, 10000 + i, '@' + i, 1000000 + i);
      Bar bar(foo, 123456 + i, 3.14159f + i, 10000 + i);
      auto name = fbb.CreateString("Hello, World!");
      auto foobar =
          CreateFooBar(fbb, &bar, name, 3.1415432432445543543 + i, '!' + i);
      vec[i] = foobar;
    }
    auto location = fbb.CreateString("http://google.com/flatbuffers/");
    auto foobarvec = fbb.CreateVector(vec, kVectorLength);
    auto foobarcontainer =
        CreateFooBarContainer(fbb, foobarvec, true, Enum_Bananas, location);
    fbb.Finish(foobarcontainer);

    len = fbb.GetSize();
    return fbb.GetBufferPointer();
  }

  int64_t Use(void* decoded) override {
    if (use_bounded_) return UseBounded();
    sum = 0;
    auto foobarcontainer = GetFooBarContainer(decoded);
    sum = 0;
    Add(foobarcontainer->initialized());
    Add(foobarcontainer->location()->Length());
    Add(foobarcontainer->fruit());
    for (unsigned int i = 0; i < foobarcontainer->list()->Length(); i++) {
      auto foobar = foobarcontainer->list()->Get(i);
      Add(foobar->name()->Length());
      Add(foobar->postfix());
      Add(static_cast<int64_t>(foobar->rating()));
      auto bar = foobar->sibling();
      Add(static_cast<int64_t>(bar->ratio()));
      Add(bar->size());
      Add(bar->time());
      auto& foo = bar->parent();
      Add(foo.count());
      Add(foo.id());
      Add(foo.length());
      Add(foo.prefix());
    }
    return sum;
  }

  int64_t UseBounded() {
    sum = 0;
    FooBarContainerBoundedView container;
    if (!FooBarContainerBoundedView::Create(
            bounded::BufferView(fbb.GetBufferPointer(), fbb.GetSize()),
            container)) {
      return 0;
    }
    bool initialized = false;
    Enum fruit = Enum_Apples;
    bounded::StringView location;
    if (!container.GetInitialized(initialized) || !container.GetFruit(fruit) ||
        !container.GetLocation(location)) {
      return 0;
    }
    Add(initialized);
    Add(static_cast<int64_t>(location.size()));
    Add(static_cast<int64_t>(fruit));

    bounded::OffsetVectorView<bounded::TableView> list;
    if (!container.GetList(list)) return 0;
    for (size_t i = 0; i < list.size(); ++i) {
      bounded::TableView raw_element;
      FooBarBoundedView element;
      bounded::StringView name;
      double rating = 0.0;
      uint8_t postfix = 0;
      BarBoundedView bar;
      float ratio = 0.0f;
      uint16_t size = 0;
      int32_t time = 0;
      FooBoundedView parent;
      uint64_t id = 0;
      int16_t count = 0;
      int8_t prefix = 0;
      uint32_t length = 0;
      if (!list.Get(i, raw_element) ||
          !FooBarBoundedView::FromTable(raw_element, element) ||
          !element.GetName(name) || !element.GetRating(rating) ||
          !element.GetPostfix(postfix) || !element.GetSibling(bar) ||
          !bar.GetRatio(ratio) || !bar.GetSize(size) || !bar.GetTime(time) ||
          !bar.GetParent(parent) || !parent.GetId(id) ||
          !parent.GetCount(count) || !parent.GetPrefix(prefix) ||
          !parent.GetLength(length)) {
        return 0;
      }
      Add(static_cast<int64_t>(name.size()));
      Add(postfix);
      Add(static_cast<int64_t>(rating));
      Add(static_cast<int64_t>(ratio));
      Add(size);
      Add(time);
      Add(count);
      Add(static_cast<int64_t>(id));
      Add(prefix);
      Add(length);
    }
    return sum;
  }

  void* Decode(void* buffer, int64_t) override { return buffer; }
  void Dealloc(void*) override {};

  FlatBufferBuilder fbb;
  bool use_bounded_;
};

}  // namespace

std::unique_ptr<Bench> NewFlatBuffersBench(int64_t initial_size,
                                           Allocator* allocator) {
  return std::unique_ptr<FlatBufferBench>(
      new FlatBufferBench(initial_size, allocator, false));
}

std::unique_ptr<Bench> NewBoundedFlatBuffersBench(int64_t initial_size,
                                                  Allocator* allocator) {
  return std::unique_ptr<FlatBufferBench>(
      new FlatBufferBench(initial_size, allocator, true));
}
