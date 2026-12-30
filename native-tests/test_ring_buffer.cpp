#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "threading/SpscRingBuffer.h"

namespace {

TEST(SpscRingBuffer, RoundsCapacityUpToPowerOfTwo) {
  clarity::SpscRingBuffer<float> ring(1000);
  EXPECT_EQ(ring.capacity(), 1024u);
  EXPECT_EQ(ring.spaceToWrite(), 1024u);
  EXPECT_EQ(ring.availableToRead(), 0u);
}

TEST(SpscRingBuffer, WriteReadPreservesOrder) {
  clarity::SpscRingBuffer<float> ring(8);
  const float input[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
  EXPECT_EQ(ring.write(input, 5), 5u);
  EXPECT_EQ(ring.availableToRead(), 5u);

  float output[5] = {};
  EXPECT_EQ(ring.read(output, 5), 5u);
  for (int i = 0; i < 5; ++i) {
    EXPECT_FLOAT_EQ(output[i], input[i]);
  }
  EXPECT_EQ(ring.availableToRead(), 0u);
}

TEST(SpscRingBuffer, WriteIsTruncatedWhenFull) {
  clarity::SpscRingBuffer<float> ring(4);
  const float input[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
  EXPECT_EQ(ring.write(input, 6), 4u);
  EXPECT_EQ(ring.spaceToWrite(), 0u);
  EXPECT_EQ(ring.write(input, 1), 0u);

  float output[4] = {};
  EXPECT_EQ(ring.read(output, 4), 4u);
  EXPECT_EQ(ring.spaceToWrite(), 4u);
}

TEST(SpscRingBuffer, WrapsAroundWithoutLosingData) {
  clarity::SpscRingBuffer<float> ring(4);
  float value = 0.0f;
  float readBack = 0.0f;
  for (int iteration = 0; iteration < 100; ++iteration) {
    for (int i = 0; i < 3; ++i) {
      value = static_cast<float>(iteration * 3 + i);
      ASSERT_EQ(ring.write(&value, 1), 1u);
    }
    for (int i = 0; i < 3; ++i) {
      ASSERT_EQ(ring.read(&readBack, 1), 1u);
      EXPECT_FLOAT_EQ(readBack, static_cast<float>(iteration * 3 + i));
    }
  }
}

TEST(SpscRingBuffer, DiscardAllDropsQueuedElements) {
  clarity::SpscRingBuffer<float> ring(8);
  const float input[] = {1.0f, 2.0f, 3.0f};
  ASSERT_EQ(ring.write(input, 3), 3u);
  ring.discardAll();
  EXPECT_EQ(ring.availableToRead(), 0u);
  EXPECT_EQ(ring.spaceToWrite(), 8u);

  ASSERT_EQ(ring.write(input, 2), 2u);
  float output[2] = {};
  ASSERT_EQ(ring.read(output, 2), 2u);
  EXPECT_FLOAT_EQ(output[0], 1.0f);
  EXPECT_FLOAT_EQ(output[1], 2.0f);
}

TEST(SpscRingBuffer, ResetEmptiesBothIndices) {
  clarity::SpscRingBuffer<float> ring(8);
  const float input[] = {1.0f, 2.0f, 3.0f, 4.0f};
  ASSERT_EQ(ring.write(input, 4), 4u);
  ring.reset();
  EXPECT_EQ(ring.availableToRead(), 0u);
  EXPECT_EQ(ring.spaceToWrite(), 8u);
}

// Exercises the single-producer / single-consumer contract with real threads.
TEST(SpscRingBuffer, ConcurrentProducerConsumerTransfersEveryValueInOrder) {
  constexpr int kTotalValues = 500000;
  clarity::SpscRingBuffer<int32_t> ring(1024);
  std::atomic<bool> producerDone{false};
  int64_t received = 0;
  bool orderBroken = false;

  std::thread producer([&]() {
    int32_t value = 0;
    while (value < kTotalValues) {
      int32_t buffer[37];
      int32_t count = 0;
      while (count < 37 && value + count < kTotalValues) {
        buffer[count] = value + count;
        ++count;
      }
      int32_t offset = 0;
      while (offset < count) {
        offset += static_cast<int32_t>(ring.write(buffer + offset, static_cast<size_t>(count - offset)));
      }
      value += count;
    }
    producerDone.store(true);
  });

  std::thread consumer([&]() {
    int32_t expected = 0;
    while (expected < kTotalValues) {
      int32_t buffer[53];
      const size_t got = ring.read(buffer, 53);
      for (size_t i = 0; i < got; ++i) {
        if (buffer[i] != expected) {
          orderBroken = true;
        }
        ++expected;
      }
    }
    received = expected;
  });

  producer.join();
  consumer.join();
  EXPECT_FALSE(orderBroken);
  EXPECT_EQ(received, kTotalValues);
  EXPECT_TRUE(producerDone.load());
}

}  // namespace
