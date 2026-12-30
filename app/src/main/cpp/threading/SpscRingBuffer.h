#ifndef CLARITY_SPSC_RING_BUFFER_H
#define CLARITY_SPSC_RING_BUFFER_H

#include <atomic>
#include <cstddef>
#include <memory>

namespace clarity {

// Single-producer / single-consumer lock-free ring buffer of plain values.
// Capacity is rounded up to a power of two; nothing is allocated after
// construction, so write()/read() are safe to call from a real-time callback.
//
// Memory ordering: the producer publishes with release on writeIndex, the
// consumer publishes with release on readIndex, both read the other index with
// acquire. That gives exactly one happens-before edge in each direction.
template <typename T>
class SpscRingBuffer {
 public:
  explicit SpscRingBuffer(size_t requestedCapacity)
      : capacity_(RoundUpToPowerOfTwo(requestedCapacity == 0 ? 1 : requestedCapacity)),
        mask_(capacity_ - 1),
        storage_(new T[capacity_]) {
    for (size_t i = 0; i < capacity_; ++i) {
      storage_[i] = T{};
    }
  }

  SpscRingBuffer(const SpscRingBuffer&) = delete;
  SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;

  size_t capacity() const { return capacity_; }

  // Producer side. Returns the number of elements actually stored.
  size_t write(const T* source, size_t count) {
    const size_t writeIndex = writeIndex_.load(std::memory_order_relaxed);
    const size_t readIndex = readIndex_.load(std::memory_order_acquire);
    const size_t freeSlots = capacity_ - (writeIndex - readIndex);
    const size_t stored = count < freeSlots ? count : freeSlots;
    for (size_t i = 0; i < stored; ++i) {
      storage_[(writeIndex + i) & mask_] = source[i];
    }
    writeIndex_.store(writeIndex + stored, std::memory_order_release);
    return stored;
  }

  // Consumer side. Returns the number of elements actually copied.
  size_t read(T* destination, size_t count) {
    const size_t readIndex = readIndex_.load(std::memory_order_relaxed);
    const size_t writeIndex = writeIndex_.load(std::memory_order_acquire);
    const size_t available = writeIndex - readIndex;
    const size_t copied = count < available ? count : available;
    for (size_t i = 0; i < copied; ++i) {
      destination[i] = storage_[(readIndex + i) & mask_];
    }
    readIndex_.store(readIndex + copied, std::memory_order_release);
    return copied;
  }

  size_t availableToRead() const {
    return writeIndex_.load(std::memory_order_acquire) - readIndex_.load(std::memory_order_acquire);
  }

  size_t spaceToWrite() const {
    return capacity_ - availableToRead();
  }

  // Consumer side. Drops every queued element without touching the write index,
  // which keeps the single-producer invariant intact.
  void discardAll() {
    readIndex_.store(writeIndex_.load(std::memory_order_acquire), std::memory_order_release);
  }

  // Both sides must be quiescent (no concurrent read()/write()).
  void reset() {
    writeIndex_.store(0, std::memory_order_relaxed);
    readIndex_.store(0, std::memory_order_relaxed);
  }

 private:
  static size_t RoundUpToPowerOfTwo(size_t value) {
    size_t power = 1;
    while (power < value) {
      power <<= 1;
    }
    return power;
  }

  const size_t capacity_;
  const size_t mask_;
  const std::unique_ptr<T[]> storage_;
  alignas(64) std::atomic<size_t> writeIndex_{0};
  alignas(64) std::atomic<size_t> readIndex_{0};
};

}  // namespace clarity

#endif  // CLARITY_SPSC_RING_BUFFER_H
