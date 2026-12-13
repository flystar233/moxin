#include "tts.h"

#include <Arduino.h>
#include <WiFi.h>

#include <algorithm>
#include <string>
#include <vector>

#include "app/app.h"
#include "board/audio.h"
#include "config.h"
#include "core/settings.h"
#include "core/runtime.h"
#include "net/wifi.h"
#include "reader/book.h"
#include "sentence.h"
#include "tts_client.h"
#include "ui/views.h"  // reader::saveProgress()

namespace tts {
namespace {

const int MAX_QUEUE = 3;      // 最多预排几句文本
const int KEEP_RANGES = 8;    // 记住最近几段 PCM 是哪一句
const int RING_MIN_KB = 32;

// ---- 模型 / 音色 ----
struct ModelDef {
  const char *id;
  const char *label;
};
const ModelDef MODELS[] = {{TTS_MODEL_EDGE, "Edge 朗读（免费）"}, {TTS_MODEL_FLASH, "qwen-audio-3.1-tts-flash"}};

struct VoiceDef {
  const char *id;
  const char *label;
};
// 微软 Edge 的中文神经网络音色（和浏览器「大声朗读」里的是同一套）
const VoiceDef EDGE_VOICES[] = {
    {"zh-CN-XiaoxiaoNeural", "晓晓（女，温暖）"},
    {"zh-CN-YunxiNeural", "云希（男，阳光）"},
    {"zh-CN-XiaoyiNeural", "晓伊（女，活泼）"},
    {"zh-CN-YunjianNeural", "云健（男，激昂）"},
    {"zh-CN-YunyangNeural", "云扬（男，播音）"},
    {"zh-CN-YunxiaNeural", "云夏（男童）"},
    {"zh-CN-liaoning-XiaobeiNeural", "晓北（东北话）"},
    {"zh-CN-shaanxi-XiaoniNeural", "晓妮（陕西话）"},
    {"zh-HK-HiuMaanNeural", "曉曼（粤语）"},
    {"zh-TW-HsiaoChenNeural", "曉臻（台湾）"},
};
const VoiceDef FLASH_VOICES[] = {
    {"longanlingxin_v3.1", "龙安灵心（女）"},
    {"xunanchuan_v3.1", "许南川（男）"},
    {"longanhuan_v3.1", "龙安欢（女）"},
    {"longanfengyue_v3.1", "龙安风悦（女）"},
};

bool isFlashModelId(const String &m) { return m == TTS_MODEL_FLASH; }

const VoiceDef *voicesOf(const String &model, int &count) {
  if (isFlashModelId(model)) {
    count = (int)(sizeof(FLASH_VOICES) / sizeof(FLASH_VOICES[0]));
    return FLASH_VOICES;
  }
  count = (int)(sizeof(EDGE_VOICES) / sizeof(EDGE_VOICES[0]));
  return EDGE_VOICES;
}

const char *defaultVoiceId(const String &model) { return isFlashModelId(model) ? TTS_VOICE_FLASH : TTS_VOICE_EDGE; }

bool voiceKnown(const String &model, const String &name) {
  int n = 0;
  const VoiceDef *v = voicesOf(model, n);
  for (int i = 0; i < n; i++)
    if (name == v[i].id) return true;
  return false;
}

uint32_t utf8Chars(const String &s) {
  uint32_t n = 0;
  for (size_t i = 0; i < s.length(); i++)
    if (((uint8_t)s[i] & 0xC0) != 0x80) n++;
  return n;
}

struct Item {
  String text;
  uint32_t off = 0;
  uint32_t endOff = 0;
};

// 一段 PCM 在整条流里的字节范围，对应正文里的一句
struct Range {
  uint32_t off, endOff;
  uint32_t startByte, endByte;
};

enum : uint8_t { ST_IDLE, ST_PLAY, ST_PAUSE, ST_STOPPING };

// ---- 共享状态 ----
SemaphoreHandle_t s_mtx = nullptr;   // 保护队列、ranges、环形缓冲、s_taskErr、s_voice/s_key
SemaphoreHandle_t s_done = nullptr;  // 两个任务退出时各给一次
TaskHandle_t s_netTask = nullptr, s_audioTask = nullptr;

volatile bool s_stop = false;
volatile bool s_paused = false;
volatile bool s_failed = false;
volatile bool s_netBusy = false;
volatile uint32_t s_written = 0;  // 合成任务写进环的累计字节
volatile uint32_t s_played = 0;   // 播放任务送进 I2S 的累计字节

uint8_t s_state = ST_IDLE;
int s_tasks = 0;                  // 这次会话建了几个任务（收尾时等它们各给一次）
bool s_say = false;               // 念一段临时文本（试听）
uint32_t s_total = 0;             // 正文长度（试听时 0）
uint32_t s_nextOff = 0;           // 下一句从哪里取
bool s_srcDone = false;           // 正文取完了
uint32_t s_curOff = 0, s_curEndOff = 0;
uint32_t s_idleAt = 0, s_pauseAt = 0, s_lastSave = 0;
int s_vol = TTS_VOL_DEFAULT;

String s_taskErr;
String s_model, s_ws, s_voice, s_key;
float s_speed = TTS_SPEED_DEFAULT;  // 语速倍率（下一句生效）
volatile uint32_t s_chars = 0;  // 本次会话已经合成多少字

Event s_event = EV_NONE;
String s_eventMsg;

std::vector<Item> s_queue;
std::vector<Range> s_ranges;

uint8_t *s_ring = nullptr;
size_t s_ringCap = 0, s_ringHead = 0, s_ringUsed = 0;

// ---- 正文取字（只在主线程用） ----
struct BookSource : speech::TextSource {
  uint32_t read(uint32_t off, char *buf, uint32_t n) override {
    const char *p = bookTextAt(off, n);
    if (!p) return 0;
    memcpy(buf, p, n);
    return n;
  }
};
BookSource s_book;

// =====================================================================
// 环形缓冲（单生产者 / 单消费者）
// =====================================================================
size_t ringFreeLocked() { return s_ringCap - s_ringUsed; }
size_t ringUsed() {
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  size_t n = s_ringUsed;
  xSemaphoreGive(s_mtx);
  return n;
}
bool ringEmpty() { return ringUsed() == 0; }

void ringClear() {
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  s_ringHead = s_ringUsed = 0;
  xSemaphoreGive(s_mtx);
}

// 写：满了就等（等的时候看 stop）。返回实际写进去的字节数
size_t ringWrite(const uint8_t *p, size_t n) {
  size_t done = 0;
  while (done < n && !s_stop) {
    bool space = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    size_t room = ringFreeLocked();
    if (room) {
      size_t k = std::min(n - done, room);
      size_t wp = (s_ringHead + s_ringUsed) % s_ringCap;
      if (k > s_ringCap - wp) k = s_ringCap - wp;
      memcpy(s_ring + wp, p + done, k);
      s_ringUsed += k;
      done += k;
      space = true;
    }
    xSemaphoreGive(s_mtx);
    if (!space) vTaskDelay(pdMS_TO_TICKS(10));
  }
  return done;
}

// 读：最多 n 字节；waitMs 内没有就返回 0
size_t ringRead(uint8_t *p, size_t n, int waitMs) {
  uint32_t t0 = millis();
  for (;;) {
    size_t got = 0;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_ringUsed) {
      size_t k = std::min(n, s_ringUsed);
      if (k > s_ringCap - s_ringHead) k = s_ringCap - s_ringHead;
      memcpy(p, s_ring + s_ringHead, k);
      s_ringHead = (s_ringHead + k) % s_ringCap;
      s_ringUsed -= k;
      got = k;
    }
    xSemaphoreGive(s_mtx);
    if (got) return got;
    if (s_stop || (int)(millis() - t0) >= waitMs) return 0;
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

struct RingSink : speech::PcmSink {
  void pcm(const uint8_t *data, size_t n) override {
    size_t w = ringWrite(data, n);
    s_written += (uint32_t)w;
  }
};
RingSink s_sink;

// =====================================================================
// 句子队列（主线程放、合成任务取）
// =====================================================================
bool queuePush(const Item &it) {
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  bool ok = (int)s_queue.size() < MAX_QUEUE;
  if (ok) s_queue.push_back(it);
  xSemaphoreGive(s_mtx);
  return ok;
}

bool queuePop(Item &it) {
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  bool ok = !s_queue.empty();
  if (ok) {
    it = s_queue.front();
    s_queue.erase(s_queue.begin());
  }
  xSemaphoreGive(s_mtx);
  return ok;
}

int queueSize() {
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  int n = (int)s_queue.size();
  xSemaphoreGive(s_mtx);
  return n;
}

// =====================================================================
// 任务
// =====================================================================
void netTask(void *) {
  RingSink sink;
  Client client;  // 整个会话复用一条 Edge 连接（每句新建连接要 1 秒多，会卡）
  while (!s_stop) {
    Item it;
    if (!queuePop(it)) {
      vTaskDelay(pdMS_TO_TICKS(40));
      continue;
    }
    if (s_stop) break;
    Params pr;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    pr.model = s_model;
    pr.voice = s_voice;
    pr.speed = s_speed;
    pr.key = s_key;
    pr.workspace = s_ws;
    xSemaphoreGive(s_mtx);

    s_netBusy = true;
    uint32_t before = s_written;
    SynthResult r = client.speak(it.text, pr, sink, &s_stop);
    s_netBusy = false;
    if (s_stop) break;
    if (r.ok) s_chars += utf8Chars(it.text);
    uint32_t after = s_written;
    if (after > before) {
      xSemaphoreTake(s_mtx, portMAX_DELAY);
      s_ranges.push_back({it.off, it.endOff, before, after});
      while ((int)s_ranges.size() > KEEP_RANGES) s_ranges.erase(s_ranges.begin());
      xSemaphoreGive(s_mtx);
    }
    if (!r.ok) {
      xSemaphoreTake(s_mtx, portMAX_DELAY);
      s_taskErr = r.error.length() ? r.error : String("合成失败");
      xSemaphoreGive(s_mtx);
      s_failed = true;
      s_stop = true;
      break;
    }
  }
  client.close();
  xSemaphoreGive(s_done);
  vTaskDelete(nullptr);
}

void audioTask(void *) {
  static int16_t pcm[1024];  // 最长 512 采样 = 21ms
  bool opened = false;
  uint32_t lastData = 0, firstAt = 0;
  uint32_t gaps = 0, gapAt = 0, maxGap = 0;  // 播放中断统计（调试用）
  while (!s_stop) {
    if (s_paused) {
      if (opened) {
        audioEnd();
        opened = false;
        firstAt = 0;
      }
      vTaskDelay(pdMS_TO_TICKS(30));
      continue;
    }
    // 一句刚开始：先攒够 2 秒再出声（最多等 1.5 秒），免得服务端头几段来得慢、一放就断
    if (!opened) {
      size_t have = ringUsed();
      if (have && !firstAt) firstAt = millis();
      if (have < 96 * 1024 && firstAt && millis() - firstAt < 1500) {
        vTaskDelay(pdMS_TO_TICKS(10));
        continue;
      }
    }
    size_t got = ringRead((uint8_t *)pcm, sizeof(pcm), 20);
    if (got >= 2) {
      if (!opened) {
        if (!audioBegin(TTS_RATE)) {
          xSemaphoreTake(s_mtx, portMAX_DELAY);
          s_taskErr = "打不开功放";
          xSemaphoreGive(s_mtx);
          s_failed = true;
          s_stop = true;
          break;
        }
        audioSetVolume(s_vol);
        opened = true;
      }
      audioWriteMono(pcm, got / 2);
      s_played += (uint32_t)(got & ~(size_t)1);
      lastData = millis();
      gapAt = 0;
    } else {
      // 两句之间有一小段空：先不关功放（开着安静），超过 3 秒才关（省电、也没底噪）
      if (opened) {
        if (!gapAt) {
          gapAt = millis();
          gaps++;
        }
        uint32_t g = millis() - gapAt;
        if (g > maxGap) maxGap = g;
      }
      if (opened && millis() - lastData > 3000) {
        audioEnd();
        opened = false;
        firstAt = 0;
      } else {
        vTaskDelay(pdMS_TO_TICKS(10));
      }
    }
  }
  if (gaps) Serial.printf("[朗读] 播放中断 %lu 次，最长 %lu ms\n", (unsigned long)gaps, (unsigned long)maxGap);
  if (opened) audioEnd();
  xSemaphoreGive(s_done);
  vTaskDelete(nullptr);
}

// =====================================================================
// 会话
// =====================================================================
bool beginSession(uint32_t off, bool say, const String &text);

void stopInternal(bool wifiOff) {
  if (s_state == ST_IDLE && s_tasks == 0 && !s_ring && !s_mtx && !s_done) {
    if (wifiOff) {
      net::off();
      setCpuFrequencyMhz(CPU_MHZ);
    }
    return;
  }
  s_stop = true;
  s_paused = false;
  // 停止超时后保持停止信号和所有资源；主循环非阻塞地回收剩余任务。
  TickType_t wait = s_state == ST_STOPPING ? 0 : pdMS_TO_TICKS(1500);
  s_state = ST_STOPPING;
  if (!runtime::join(s_tasks, [wait]() { return xSemaphoreTake(s_done, wait) == pdTRUE; })) {
    if (wait) Serial.println("[朗读] 等待后台任务退出");
    return;
  }
  s_netTask = s_audioTask = nullptr;
  audioEnd();  // 兜底：正常情况下播放任务退出时已经关了

  {
    if (s_mtx) {
      xSemaphoreTake(s_mtx, portMAX_DELAY);
      s_queue.clear();
      s_ranges.clear();
      s_ringHead = s_ringUsed = 0;
      s_taskErr = "";
      xSemaphoreGive(s_mtx);
      vSemaphoreDelete(s_mtx);
      s_mtx = nullptr;
    }
    if (s_done) {
      vSemaphoreDelete(s_done);
      s_done = nullptr;
    }
    if (s_ring) {
      free(s_ring);
      s_ring = nullptr;
    }
    s_ringCap = 0;
  }
  bookSpeechMode(false);
  s_state = ST_IDLE;
  s_say = false;
  s_stop = false;
  s_paused = false;
  s_failed = false;
  s_netBusy = false;
  if (wifiOff) {
    WiFi.setSleep(true);  // 恢复 Wi-Fi 省电
    net::off();
    setCpuFrequencyMhz(CPU_MHZ);
  }
  Serial.println("[朗读] 结束");
}

// 取当前播到哪一句（按已经送进 I2S 的字节数，在 ranges 里找）
uint32_t currentOffset() {
  uint32_t played = s_played;
  uint32_t off = s_curOff;
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  for (auto &r : s_ranges) {
    if (played >= r.startByte && played < r.endByte) {
      off = r.off;
      s_curEndOff = r.endOff;
      break;
    }
  }
  // 播过头的旧记录删掉（留最后一条，用来兜底）
  while (s_ranges.size() > 1 && s_ranges.front().endByte <= played) s_ranges.erase(s_ranges.begin());
  xSemaphoreGive(s_mtx);
  return off;
}

bool beginSession(uint32_t off, bool say, const String &text) {
  if (s_state != ST_IDLE) stopInternal(true);
  if (s_state == ST_STOPPING) return false;
  Settings &st = settings();
  if (!st.wifiOn) {
    s_taskErr = "Wi-Fi 已关闭（系统设置 → Wi-Fi 设置）";
    return false;
  }
  String model = st.ttsModel.length() ? st.ttsModel : String(TTS_MODEL_EDGE);
  if (!isFlashModelId(model)) model = TTS_MODEL_EDGE;  // 不认识的模型名统一算 Edge
  if (isFlashModelId(model) && !st.ttsKey.length()) {
    s_taskErr = "这个模型要先填 API Key";
    return false;
  }
  if (isFlashModelId(model) && !st.ttsWs.length()) {
    s_taskErr = "这个模型要先填业务空间 ID";
    return false;
  }
  if (!net::hasCredentials()) {
    s_taskErr = "还没配网（Wi-Fi 设置 → 连接网络）";
    return false;
  }
  if (!say && !bookIsOpen()) {
    s_taskErr = "没有打开的书";
    return false;
  }
  if (net::busy()) {
    s_taskErr = "Wi-Fi 正忙（配网、传书或后台对时），过一会儿再试";
    return false;
  }
  if (!say && off >= bookSize()) off = 0;

  if (WiFi.status() != WL_CONNECTED) {
    app::busy("正在连接 Wi-Fi…");
    String why;
    if (!net::connect(15000, &why)) {
      net::off();
      s_taskErr = why.length() ? why : String("连不上 Wi-Fi");
      return false;
    }
  }
  WiFi.setSleep(false);  // 朗读时关掉 Wi-Fi 省电：开着的话音频流会一顿一顿的

  bookSpeechMode(true);
  // 预读缓冲：PSRAM 不够就往下降
  s_ring = nullptr;
  s_ringCap = 0;
  for (size_t kb = TTS_RING_KB; kb >= RING_MIN_KB; kb /= 2) {
    s_ring = (uint8_t *)ps_malloc(kb * 1024);
    if (s_ring) {
      s_ringCap = kb * 1024;
      break;
    }
  }
  if (!s_ring) {
    bookSpeechMode(false);
    s_taskErr = "内存不够（朗读缓冲）";
    net::off();
    return false;
  }

  s_mtx = xSemaphoreCreateMutex();
  s_done = xSemaphoreCreateCounting(2, 0);
  if (!s_mtx || !s_done) {
    if (s_mtx) vSemaphoreDelete(s_mtx);
    if (s_done) vSemaphoreDelete(s_done);
    s_mtx = s_done = nullptr;
    free(s_ring);
    s_ring = nullptr;
    s_ringCap = 0;
    bookSpeechMode(false);
    s_taskErr = "内存不够（朗读）";
    net::off();
    return false;
  }

  setCpuFrequencyMhz(240);
  s_say = say;
  s_total = say ? 0 : bookSize();
  s_nextOff = off;
  s_srcDone = false;
  s_curOff = off;
  s_curEndOff = 0;
  s_written = s_played = 0;
  s_idleAt = s_pauseAt = s_lastSave = 0;
  s_stop = s_paused = s_failed = s_netBusy = false;
  s_tasks = 0;
  s_taskErr = "";
  String voice = st.ttsVoice;
  if (!voiceKnown(model, voice)) voice = defaultVoiceId(model);
  s_model = model;
  s_ws = st.ttsWs;
  s_voice = voice;
  s_key = st.ttsKey;
  s_vol = st.ttsVolume;
  s_speed = constrain(st.ttsSpeed, TTS_SPEED_MIN, TTS_SPEED_MAX);
  s_chars = 0;
  ringClear();
  if (say) {
    Item it;
    it.text = text;
    queuePush(it);
    s_srcDone = true;
  }
  if (xTaskCreatePinnedToCore(netTask, "tts_net", 16384, nullptr, 3, &s_netTask, 0) != pdPASS) {
    s_netTask = nullptr;
    stopInternal(true);
    s_taskErr = "建不了合成任务（内存不够）";
    return false;
  }
  s_tasks = 1;
  if (xTaskCreatePinnedToCore(audioTask, "tts_audio", 4096, nullptr, 4, &s_audioTask, 1) != pdPASS) {
    s_audioTask = nullptr;
    stopInternal(true);
    s_taskErr = "建不了播放任务（内存不够）";
    return false;
  }
  s_tasks = 2;
  s_state = ST_PLAY;
  s_event = EV_NONE;
  s_eventMsg = "";
  app::invalidate(Refresh::Partial);  // 把"正在连接 Wi-Fi…"的提示框盖掉
  Serial.printf("[朗读] 开始（%s），缓冲 %u KB\n", say ? "试听" : "正文", (unsigned)(s_ringCap / 1024));
  return true;
}

}  // namespace

// =====================================================================
// 对外接口
// =====================================================================
bool ready(String *why) {
  const Settings &st = settings();
  String w;
  String model = st.ttsModel.length() ? st.ttsModel : String(TTS_MODEL_EDGE);
  if (!st.wifiOn) w = "Wi-Fi 已关闭";
  else if (isFlashModelId(model) && !st.ttsKey.length()) w = "这个模型要填 API Key";
  else if (isFlashModelId(model) && !st.ttsWs.length()) w = "这个模型要填业务空间 ID";
  else if (!net::hasCredentials()) w = "还没配网";
  if (why) *why = w;
  return w.length() == 0;
}

bool start(uint32_t off) {
  if (!bookIsOpen()) {
    s_taskErr = "没有打开的书";
    return false;
  }
  return beginSession(off, false, String());
}

bool say(const String &text) {
  if (!text.length()) {
    s_taskErr = "没有要读的字";
    return false;
  }
  return beginSession(0, true, text);
}

void stop() {
  if (s_state == ST_IDLE) return;
  bool wasSay = s_say;
  stopInternal(true);
  if (!wasSay && bookIsOpen()) reader::saveProgress();
  app::invalidate(Refresh::Partial);  // 页脚的"朗读中"要擦掉
}

void togglePause() {
  if (s_state == ST_PLAY) {
    s_state = ST_PAUSE;
    s_paused = true;
    s_pauseAt = millis();
    app::invalidate(Refresh::Partial);
  } else if (s_state == ST_PAUSE) {
    s_state = ST_PLAY;
    s_paused = false;
    app::invalidate(Refresh::Partial);
  }
}

bool active() { return s_state != ST_IDLE; }
bool paused() { return s_state == ST_PAUSE; }
uint32_t offset() { return s_curOff; }
uint32_t charsUsed() { return s_chars; }
String lastError() { return s_state == ST_STOPPING ? String("正在停止，请稍后重试") : s_taskErr; }

String statusText() {
  if (s_state == ST_STOPPING) return "正在停止";
  if (s_state == ST_PAUSE) return "朗读暂停";
  if (s_state == ST_PLAY) return "朗读中";
  return "";
}

bool jumpTo(uint32_t off) {
  if (s_say || s_state == ST_STOPPING) return false;
  if (s_state == ST_IDLE) return start(off);
  stopInternal(false);  // Wi-Fi 留着
  if (s_state == ST_STOPPING) return false;
  return beginSession(off, false, String());
}

bool nextSentence() {
  if (s_state == ST_IDLE || s_state == ST_STOPPING || s_say) return false;
  uint32_t from = s_curEndOff > s_curOff ? s_curEndOff : s_curOff;
  speech::Sentence s;
  if (!speech::nextSentence(s_book, s_total, from, TTS_MAX_CHARS, TTS_MIN_CHARS, s)) return false;
  return jumpTo(s.off);
}

bool prevSentence() {
  if (s_state == ST_IDLE || s_state == ST_STOPPING || s_say) return false;
  uint32_t back = 0;
  if (!speech::prevSentenceStart(s_book, s_total, s_curOff, TTS_MAX_CHARS, TTS_MIN_CHARS, back)) return false;
  return jumpTo(back);
}

void setVolume(int vol) {
  s_vol = constrain(vol, 0, 100);
  audioSetVolume(s_vol);
}

// 语速只影响后一句开始合成的那一句
void setSpeed(float speed) {
  float v = constrain(speed, TTS_SPEED_MIN, TTS_SPEED_MAX);
  if (!s_mtx) {
    s_speed = v;
    return;
  }
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  s_speed = v;
  xSemaphoreGive(s_mtx);
}

void setVoice(const String &voice) {
  if (!s_mtx) {
    s_voice = voice;
    return;
  }
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  s_voice = voice;
  xSemaphoreGive(s_mtx);
}

void setKey(const String &key) {
  if (!s_mtx) {
    s_key = key;
    return;
  }
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  s_key = key;
  xSemaphoreGive(s_mtx);
}

void setModel(const String &model, const String &workspace) {
  String m = model.length() ? model : String(TTS_MODEL_EDGE);
  if (!isFlashModelId(m)) m = TTS_MODEL_EDGE;
  String v = s_voice;
  if (!voiceKnown(m, v)) v = defaultVoiceId(m);
  if (!s_mtx) {
    s_model = m;
    s_ws = workspace;
    s_voice = v;
    return;
  }
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  s_model = m;
  s_ws = workspace;
  s_voice = v;
  xSemaphoreGive(s_mtx);
}

Event pollEvent(String &msg) {
  Event e = s_event;
  s_event = EV_NONE;
  msg = s_eventMsg;
  s_eventMsg = "";
  return e;
}

void tick() {
  if (s_state == ST_STOPPING) { stopInternal(true); return; }
  if (s_state == ST_IDLE) return;
  uint32_t now = millis();

  if (s_failed) {
    String msg;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    msg = s_taskErr;
    xSemaphoreGive(s_mtx);
    Serial.printf("[朗读] 失败：%s\n", msg.c_str());
    stopInternal(true);
    s_event = EV_ERROR;
    s_eventMsg = msg;
    return;
  }

  // 1. 从正文里按句取，排队等合成（暂停时也预取，恢复时不用等）
  while (!s_srcDone && queueSize() < MAX_QUEUE) {
    if (s_say) {
      s_srcDone = true;
      break;
    }
    speech::Sentence s;
    if (!speech::nextSentence(s_book, s_total, s_nextOff, TTS_MAX_CHARS, TTS_MIN_CHARS, s)) {
      s_srcDone = true;
      break;
    }
    std::string text;
    if (speech::sentenceText(s_book, s, text) && !text.empty()) {
      Item it;
      it.text = String(text.c_str());
      it.off = s.off;
      it.endOff = s.off + s.len;
      if (!queuePush(it)) break;
    }
    s_nextOff = s.off + s.len;
    if (s.last) s_srcDone = true;
  }

  // 2. 跟着正在播的那一句翻页
  if (!s_say) {
    uint32_t cur = currentOffset();
    if (cur != s_curOff) s_curOff = cur;
    // 每一轮都看一下页码：菜单开着的这段时间句子会往下走，关掉菜单后要能追上
    if (settings().ttsAutoPage && s_state == ST_PLAY && app::rootIsReader() && app::top() && app::top()->isRoot()) {
      int p = bookPageOf(s_curOff);
      if (p != bookPage()) {
        bookSetPage(p);
        app::invalidate(Refresh::Partial);
        if (now - s_lastSave > 20000) {
          s_lastSave = now;
          reader::saveProgress();
        }
      }
    }
  }

  // 3. 读完了：正文取完、队列空、缓冲放空、合成任务闲着
  bool done = s_srcDone && queueSize() == 0 && ringEmpty() && !s_netBusy && !s_paused;
  if (done) {
    if (!s_idleAt) {
      s_idleAt = now;
    } else if (now - s_idleAt > 700) {
      bool wasSay = s_say;
      stopInternal(true);
      if (!wasSay) {
        reader::saveProgress();
        s_event = EV_DONE;
        s_eventMsg = "";
      }
      return;
    }
  } else {
    s_idleAt = 0;
  }

  // 4. 暂停太久：自动结束，关 Wi-Fi 省电
  if (s_state == ST_PAUSE && s_pauseAt && now - s_pauseAt > TTS_PAUSE_STOP_MS) {
    stopInternal(true);
    s_event = EV_DONE;
    s_eventMsg = "暂停太久，已停止";
  }
}

// =====================================================================
// 模型、音色
// =====================================================================
int modelCount() { return (int)(sizeof(MODELS) / sizeof(MODELS[0])); }
const char *modelId(int i) { return MODELS[constrain(i, 0, modelCount() - 1)].id; }

String modelLabel(const String &model) {
  for (const ModelDef &m : MODELS)
    if (model == m.id) return m.label;
  return String(MODELS[0].label);
}

String defaultVoice(const String &model) { return defaultVoiceId(model); }
// 元/万字符（Edge 朗读免费，返回 0）
float modelPrice(const String &model) { return isFlashModelId(model) ? TTS_PRICE_FLASH : 0.0f; }

int voiceCount(const String &model) {
  int n = 0;
  voicesOf(model, n);
  return n;
}

const char *voiceName(const String &model, int i) {
  int n = 0;
  const VoiceDef *v = voicesOf(model, n);
  return v[constrain(i, 0, n - 1)].id;
}

String voiceLabel(const String &model, const String &name) {
  int n = 0;
  const VoiceDef *v = voicesOf(model, n);
  for (int i = 0; i < n; i++)
    if (name == v[i].id) return v[i].label;  // 菜单里只显示中文名，名字太长会把左边的标题挤掉
  return name.length() ? name : String(defaultVoiceId(model));
}

}  // namespace tts
