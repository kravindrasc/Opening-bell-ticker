#include "http_util.h"
#include "netwatch.h"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

// Feeds the response body to the JSON parser one byte at a time, while:
//  - reading from the network in 1KB blocks (byte-at-a-time TLS reads are very slow)
//  - waiting patiently for slow packets instead of giving up after 1s
//  - undoing HTTP "chunked" encoding, which ESPN uses for its scoreboards
// We stay on HTTP/1.1 on purpose: with HTTP/1.0 the server hangs up right after
// sending, and the ESP32's TLS client can then drop the last part of the response.
class BodyReader {
 public:
  BodyReader(Client& c, bool chunked, int contentLength, uint32_t timeoutMs)
      : client_(c), chunked_(chunked), remaining_(chunked ? 0 : contentLength), timeoutMs_(timeoutMs) {}

  int read() {
    if (chunked_) {
      if (remaining_ == 0) {
        if (done_ || !startChunk()) return -1;
      }
      int c = rawRead();
      if (c < 0) return -1;
      if (--remaining_ == 0) { rawRead(); rawRead(); }  // CRLF after chunk data
      return c;
    }
    if (remaining_ == 0) return -1;  // known length fully read
    int c = rawRead();
    if (c >= 0 && remaining_ > 0) remaining_--;
    return c;
  }

  size_t readBytes(char* buf, size_t n) {
    size_t i = 0;
    for (; i < n; i++) {
      int c = read();
      if (c < 0) break;
      buf[i] = (char)c;
    }
    return i;
  }

 private:
  // Reads the "1a2b\r\n" size line that starts each chunk. Size 0 = end of body.
  bool startChunk() {
    String line;
    for (;;) {
      int c = rawRead();
      if (c < 0) return false;
      if (c == '\n') break;
      if (c != '\r') line += (char)c;
    }
    remaining_ = strtol(line.c_str(), nullptr, 16);
    if (remaining_ <= 0) { done_ = true; return false; }
    return true;
  }

  int rawRead() {
    if (pos_ < len_) return buf_[pos_++];
    uint32_t start = millis();
    while (client_.available() == 0) {
      if (!client_.connected() && client_.available() == 0) return -1;
      if (millis() - start > timeoutMs_) return -1;
      delay(2);
    }
    int n = client_.read(buf_, sizeof(buf_));
    if (n <= 0) return -1;
    len_ = n;
    pos_ = 0;
    return buf_[pos_++];
  }

  Client& client_;
  bool chunked_;
  long remaining_;   // bytes left in this chunk, or in the whole body; -1 = unknown length
  uint32_t timeoutMs_;
  bool done_ = false;
  uint8_t buf_[1024];
  int len_ = 0, pos_ = 0;
};

long httpPipe(const String& url, const std::function<void(const uint8_t*, size_t)>& sink) {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(15000);
  http.setUserAgent("Mozilla/5.0 (compatible; LEDTicker/" FIRMWARE_VERSION ")");
  const char* headerKeys[] = {"Transfer-Encoding"};
  http.collectHeaders(headerKeys, 1);
  if (!http.begin(client, url)) return -1;
  int code = http.GET();
  netResult(code > 0);  // (any answer, even an error, means the connection works: netwatch.h)
  if (code != HTTP_CODE_OK) {
    Serial.printf("[http] %d %s\n", code, url.c_str());
    http.end();
    return -1;
  }
  bool chunked = http.header("Transfer-Encoding").indexOf("chunked") >= 0;
  BodyReader body(*http.getStreamPtr(), chunked, http.getSize(), 15000);
  char buf[1024];
  long total = 0;
  for (;;) {
    size_t n = body.readBytes(buf, sizeof(buf));
    if (n == 0) break;
    sink((const uint8_t*)buf, n);
    total += n;
  }
  http.end();
  return total;
}

bool httpGetJson(const String& url, JsonDocument& out, JsonDocument& filter, int* statusOut) {
  WiFiClientSecure client;
  // Public, read-only data, so we skip certificate pinning (certs rotate and would
  // eventually brick the device). Nothing secret is sent except the optional Finnhub key.
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(15000);
  http.setUserAgent("Mozilla/5.0 (compatible; LEDTicker/" FIRMWARE_VERSION ")");
  const char* headerKeys[] = {"Transfer-Encoding"};
  http.collectHeaders(headerKeys, 1);
  if (!http.begin(client, url)) return false;

  int code = http.GET();
  netResult(code > 0);  // (any answer, even an error, means the connection works: netwatch.h)
  if (statusOut) *statusOut = code;
  if (code != HTTP_CODE_OK) {
    Serial.printf("[http] %d %s\n", code, url.c_str());
    http.end();
    return false;
  }

  bool chunked = http.header("Transfer-Encoding").indexOf("chunked") >= 0;
  BodyReader body(*http.getStreamPtr(), chunked, http.getSize(), 15000);
  DeserializationError err =
      deserializeJson(out, body, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(20));
  http.end();
  if (err) {
    Serial.printf("[http] JSON error %s for %s\n", err.c_str(), url.c_str());
    return false;
  }
  return true;
}
