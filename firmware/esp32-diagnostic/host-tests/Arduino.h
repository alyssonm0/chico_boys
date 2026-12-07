#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

extern uint32_t fakeNow;
extern std::deque<uint8_t> uartIn;
extern std::vector<uint8_t> uartOut;
inline uint32_t millis() { return fakeNow; }
constexpr uint32_t SERIAL_8N1 = 0;
class HardwareSerial {
 public:
  explicit HardwareSerial(int) {}
  void setRxBufferSize(size_t) {}
  void setTxBufferSize(size_t) {}
  void begin(uint32_t, uint32_t, int, int) {}
  int read() {
    if (uartIn.empty()) return -1;
    const auto value = uartIn.front();
    uartIn.pop_front();
    return value;
  }
  int availableForWrite() const { return 512; }
  size_t write(const uint8_t* buffer, size_t size) {
    uartOut.insert(uartOut.end(), buffer, buffer + size);
    return size;
  }
};
struct MockSerial {
  void println(const char*) {}
  template<class... Args> void printf(const char*, Args...) {}
};
extern MockSerial Serial;
