// Simulador do processamento de borda sobre leituras gravadas.
//
// Lê as leituras do fluxo BRUTO (uma a cada 10 s) e as impressões registradas,
// passa as leituras, na ordem, pelos mesmos DeadbandMode e SdtMode do firmware
// (src/core/edge_modes) e mede, para cada combinação de parâmetros:
//   1. mensagens enviadas (e % do bruto);
//   2. bytes enviados: payload JSON (montado pelo mesmo buildPayload do
//      firmware) e pacote MQTT (payload + tópico + cabeçalho), e % do bruto;
//   3. fidelidade: erro entre a série reconstruída pelo receptor e a bruta
//      (deadband: o último valor enviado vale até o próximo; SDT: interpolação
//      linear entre os pontos enviados), média e máximo, por sensor;
//   4. impressões: em cada impressão (de início até fim + margem), se houve
//      envio por mudança ("detectada") e quanto o maior valor que o receptor
//      viu ficou abaixo do pico bruto ("perda de pico").
// Se receber as ventilações registradas (janela aberta), marca em cada
// impressão quantos minutos da janela avaliada tiveram ventilação, para
// interpretar a detecção e a perda de pico (não muda as métricas).
//
// Normalmente é chamado por tools/simular.sh, que exporta os dados do
// banco. Uso direto:
//   simulador --leituras L.csv [--impressoes I.csv] [--ventilacoes V.csv]
//             [--saida DIR] [--id ID] [--prefixo esp32] [--pm25 5] [--hcho 0.01] [--voc 10] [--alfa 0.5] [--confirmacao 1]
//             [--heartbeat 600] [--margem 10] [--congelado 12]
// --pm25/--hcho/--voc/--alfa/--confirmacao/--heartbeat aceitam listas
// separadas por vírgula (ex.: --pm25 2,3,4,5); todas as combinações são
// simuladas. Os limiares também são o desvio E do SDT. Heartbeat e margem em
// segundos/minutos, respectivamente. --congelado N: N ou mais leituras
// seguidas com os campos do PMS idênticos são tratadas como PMS sem leitura
// (padrão 12 = 2 min; 0 desliga). --base, --suave, --percentil e --z: efeito
// das impressões nos sensores (impressoes_sensores.csv; ver "Efeito da
// impressão nos sensores"; provisórios: 30 min, 5 min, 95 e 3).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "core/edge_modes.h"
#include "core/payload.h"

using edge::SendReason;

namespace {

// --- Dados ------------------------------------------------------------------

struct Row {
  int64_t tMs;  // horário da leitura (epoch, ms), como gravado pelo backend (chegada)
  int64_t devMs;  // relógio do ESP32 (ver deviceClock): o que os algoritmos usam
  Telemetry t;  // t.pms_missing: PMS sem leitura (null no banco ou trecho congelado)
  std::string pmsKey;  // campos do PMS como vieram no CSV (para achar trechos congelados)
};

struct PrintEvent {
  int64_t startMs, endMs;
  std::string filament;
};

struct Interval {
  int64_t startMs, endMs;
};

struct Sent {
  size_t idx;         // índice da amostra enviada
  SendReason reason;
  uint32_t ageMs;     // SDT: a amostra é anterior ao envio
};

struct Params {
  std::string mode;   // "bruto", "deadband" ou "sdt"
  float pm25, hcho, voc, alpha;
  int confirm;
  uint32_t heartbeatMs;
};

// Sensores avaliados na fidelidade e nas impressões.
struct Sensor {
  const char* name;
  float (*get)(const Telemetry&);
  bool (*valid)(const Telemetry&);
};

float getPm25(const Telemetry& t) { return t.pm25; }
float getHcho(const Telemetry& t) { return t.hcho; }
float getVoc(const Telemetry& t) { return static_cast<float>(t.voc_index); }
bool pmsValid(const Telemetry& t) { return !t.pms_missing; }
bool vocValid(const Telemetry& t) { return t.voc_index > 0; }

const Sensor kSensors[] = {
    {"pm25", getPm25, pmsValid},
    {"hcho", getHcho, pmsValid},
    {"voc", getVoc, vocValid},
};
constexpr int kNumSensors = 3;

// --- Leitura dos CSV ---------------------------------------------------------

std::vector<std::string> splitCsv(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false;
  for (char c : line) {
    if (c == '"') {
      quoted = !quoted;
    } else if (c == ',' && !quoted) {
      out.push_back(cur);
      cur.clear();
    } else if (c != '\r' && c != '\n') {
      cur += c;
    }
  }
  out.push_back(cur);
  return out;
}

double num(const std::string& s) { return s.empty() ? 0.0 : atof(s.c_str()); }

bool readLines(const char* path, std::vector<std::vector<std::string>>& rows) {
  FILE* f = fopen(path, "r");
  if (!f) return false;
  char buf[4096];
  bool header = true;
  while (fgets(buf, sizeof(buf), f)) {
    if (header) { header = false; continue; }
    if (buf[0] == '\n' || buf[0] == '\0') continue;
    rows.push_back(splitCsv(buf));
  }
  fclose(f);
  return true;
}

// Colunas: t_ms,pm1,pm25,pm10,count_03um,temperature,humidity,hcho,iqar,
//          voc_index,nox_index,sraw_voc,sraw_nox,uptime_s,rssi
bool loadReadings(const char* path, std::vector<Row>& out) {
  std::vector<std::vector<std::string>> lines;
  if (!readLines(path, lines)) return false;
  for (const auto& c : lines) {
    if (c.size() < 15) continue;
    Row r = {};
    r.tMs = static_cast<int64_t>(num(c[0]));
    r.t.pm1 = static_cast<uint16_t>(num(c[1]));
    r.t.pm25 = static_cast<uint16_t>(num(c[2]));
    r.t.pm10 = static_cast<uint16_t>(num(c[3]));
    r.t.count_03um = static_cast<uint16_t>(num(c[4]));
    r.t.temperature = static_cast<float>(num(c[5]));
    r.t.humidity = static_cast<float>(num(c[6]));
    r.t.hcho = static_cast<float>(num(c[7]));
    r.t.iqar = static_cast<int>(num(c[8]));
    r.t.voc_index = static_cast<int32_t>(num(c[9]));  // vazio (null) -> 0 = indisponível
    r.t.nox_index = static_cast<int32_t>(num(c[10]));
    r.t.sraw_voc = static_cast<int32_t>(num(c[11]));
    r.t.sraw_nox = static_cast<int32_t>(num(c[12]));
    r.t.uptime_s = static_cast<uint32_t>(num(c[13]));
    r.t.rssi = static_cast<int>(num(c[14]));
    // PMS sem leitura: o firmware publica null (campo vazio no CSV).
    r.t.pms_missing = c[2].empty();
    for (int k = 1; k <= 7; k++) r.pmsKey += c[k] + ",";
    out.push_back(r);
  }
  return true;
}

// Colunas: inicio_ms,fim_ms,filamento
bool loadEvents(const char* path, std::vector<PrintEvent>& out) {
  std::vector<std::vector<std::string>> lines;
  if (!readLines(path, lines)) return false;
  for (const auto& c : lines) {
    if (c.size() < 3) continue;
    out.push_back({static_cast<int64_t>(num(c[0])), static_cast<int64_t>(num(c[1])), c[2]});
  }
  return true;
}

// Colunas: inicio_ms,fim_ms
bool loadIntervals(const char* path, std::vector<Interval>& out) {
  std::vector<std::vector<std::string>> lines;
  if (!readLines(path, lines)) return false;
  for (const auto& c : lines) {
    if (c.size() < 2) continue;
    out.push_back({static_cast<int64_t>(num(c[0])), static_cast<int64_t>(num(c[1]))});
  }
  return true;
}

// Minutos de [a, b] cobertos pelos intervalos (que não se sobrepõem entre si).
double overlapMin(const std::vector<Interval>& iv, int64_t a, int64_t b) {
  int64_t ms = 0;
  for (const Interval& v : iv) {
    const int64_t s = std::max(a, v.startMs), e = std::min(b, v.endMs);
    if (e > s) ms += e - s;
  }
  return ms / 60000.0;
}

// Trechos congelados: antes da correção do firmware, quando o PMS parava (mau
// contato), a última leitura era repetida como se fosse nova. Leituras reais
// sempre variam em algum dos 7 campos do PMS (a contagem de partículas muda a
// cada segundo), então `minRun` ou mais leituras seguidas idênticas são
// tratadas como PMS sem leitura. A primeira do trecho é real e fica.
// Retorna {leituras descartadas, trechos}.
std::pair<size_t, size_t> markFrozen(std::vector<Row>& rows, size_t minRun) {
  size_t marked = 0, runs = 0;
  if (minRun < 2) return {0, 0};
  size_t start = 0;
  for (size_t i = 1; i <= rows.size(); i++) {
    const bool same = i < rows.size() && !rows[i].t.pms_missing && !rows[start].t.pms_missing &&
                      rows[i].pmsKey == rows[start].pmsKey;
    if (same) continue;
    if (i - start >= minRun) {
      for (size_t k = start + 1; k < i; k++) rows[k].t.pms_missing = true;
      marked += i - start - 1;
      runs++;
    }
    start = i;
  }
  return {marked, runs};
}

// --- Efeito da impressão nos sensores ----------------------------------------
// Independe do deadband/SDT: mostra se a impressão aparece nos dados brutos,
// nos sinais que NÃO se adaptam ao ambiente (o índice de VOC se adapta e fica
// instável depois de um reinício).
//
// 1. Cada sinal é suavizado: média móvel das leituras dos últimos `suave` min.
// 2. Base: média e desvio-padrão da série suavizada nos `base` min antes do
//    início. Efeito: pico da série suavizada na impressão (até o fim + margem)
//    menos a média da base (no sraw_voc, a QUEDA). z = efeito / desvio da base
//    (com mínimo igual à resolução do sinal).
// 3. Limiar de cada sinal, medido nos próprios dados: o percentil `percentil`
//    do z em janelas SEM evento de mesma duração (sem impressão, ventilação ou
//    reinício nas 3 h anteriores), nunca abaixo de `z`. Assim a taxa de alarme
//    falso por sinal fica em torno de (100 - percentil) %.
// 4. Classificação: forte = 2 ou mais sinais acima do limiar; fraco = 1;
//    não = 0. A saída informa a taxa de alarme falso de cada classe nas
//    janelas sem evento.
// PROVISÓRIO: 30 min de base, 5 min de suavização, percentil 95, piso z 3 e a
// regra forte/fraco (tratamento estatístico descritivo).
struct EffectSignal {
  const char* name;
  double (*get)(const Telemetry&);
  bool (*valid)(const Telemetry&);
  double direction;  // +1: sobe com a emissão; -1: cai
  double minStd;     // resolução do sinal
};

double effCount(const Telemetry& t) { return t.count_03um / 100.0; }  // partículas/cm³
double effPm25(const Telemetry& t) { return t.pm25; }
double effSraw(const Telemetry& t) { return t.sraw_voc; }
double effHcho(const Telemetry& t) { return t.hcho; }
bool srawValid(const Telemetry& t) { return t.sraw_voc > 0; }

const EffectSignal kEffectSignals[] = {
    {"contagem", effCount, pmsValid, +1, 0.01},
    {"pm25", effPm25, pmsValid, +1, 1.0},
    {"sraw_voc", effSraw, srawValid, -1, 1.0},
    {"hcho", effHcho, pmsValid, +1, 0.001},
};
constexpr int kNumEffect = 4;
constexpr size_t kMinBaseSamples = 10;   // 100 s de base, no mínimo
constexpr size_t kMinNullWindows = 20;   // menos que isso: limiar marcado "poucos dados"
constexpr int64_t kNullStepMs = 15 * 60000;
constexpr int64_t kAfterBootMs = 3 * 3600000;  // índices e sensores ainda se ajustando

// Série suavizada de um sinal, com somas acumuladas para obter média e desvio
// de qualquer trecho. Os valores são guardados menos `offset` (o primeiro
// valor válido), para as somas de quadrados não perderem precisão.
struct Smoothed {
  std::vector<char> ok;
  std::vector<double> v;           // suavizado (menos offset)
  std::vector<double> cnt, sum, sum2;  // acumulados, tamanho n + 1
  double offset = 0;
};

Smoothed smoothSignal(const std::vector<Row>& rows, const EffectSignal& sig, int64_t windowMs) {
  const size_t n = rows.size();
  Smoothed sm;
  sm.ok.assign(n, 0);
  sm.v.assign(n, 0);
  sm.cnt.assign(n + 1, 0);
  sm.sum.assign(n + 1, 0);
  sm.sum2.assign(n + 1, 0);
  bool haveOffset = false;
  double wsum = 0;
  size_t wn = 0, lo = 0;
  for (size_t i = 0; i < n; i++) {
    const bool valid = sig.valid(rows[i].t);
    if (valid) {
      const double x = sig.get(rows[i].t);
      if (!haveOffset) { sm.offset = x; haveOffset = true; }
      wsum += x - sm.offset;
      wn++;
    }
    // janela (t - windowMs, t]
    while (rows[lo].tMs <= rows[i].tMs - windowMs) {
      if (sig.valid(rows[lo].t)) { wsum -= sig.get(rows[lo].t) - sm.offset; wn--; }
      lo++;
    }
    sm.cnt[i + 1] = sm.cnt[i];
    sm.sum[i + 1] = sm.sum[i];
    sm.sum2[i + 1] = sm.sum2[i];
    if (valid && wn > 0) {
      sm.ok[i] = 1;
      sm.v[i] = wsum / wn;
      sm.cnt[i + 1] += 1;
      sm.sum[i + 1] += sm.v[i];
      sm.sum2[i + 1] += sm.v[i] * sm.v[i];
    }
  }
  return sm;
}

// Primeira leitura com tMs >= t.
size_t indexAt(const std::vector<Row>& rows, int64_t t) {
  return std::lower_bound(rows.begin(), rows.end(), t,
                          [](const Row& r, int64_t x) { return r.tMs < x; }) - rows.begin();
}

struct Effect {
  bool ok = false;  // havia base e leituras na janela
  double baseMean = 0, baseStd = 0, peak = 0, effect = 0, z = 0;
};

Effect effectAt(const std::vector<Row>& rows, const Smoothed& sm, const EffectSignal& sig,
                int64_t baseStart, int64_t start, int64_t end) {
  Effect e;
  const size_t a = indexAt(rows, baseStart), b = indexAt(rows, start), c = indexAt(rows, end + 1);
  const double n = sm.cnt[b] - sm.cnt[a];
  if (n < kMinBaseSamples) return e;
  const double s = sm.sum[b] - sm.sum[a], s2 = sm.sum2[b] - sm.sum2[a];
  bool hasPeak = false;
  double peak = 0;
  for (size_t i = b; i < c; i++) {
    if (!sm.ok[i]) continue;
    if (!hasPeak || sig.direction * sm.v[i] > sig.direction * peak) peak = sm.v[i];
    hasPeak = true;
  }
  if (!hasPeak) return e;
  const double mean = s / n;
  e.baseMean = mean + sm.offset;
  e.baseStd = sqrt(std::max(0.0, (s2 - s * s / n) / (n - 1)));
  e.peak = peak + sm.offset;
  e.effect = sig.direction * (peak - mean) + 0.0;  // + 0.0: evita "-0" na saída
  e.z = e.effect / std::max(e.baseStd, sig.minStd);
  e.ok = true;
  return e;
}

double percentile(std::vector<double> v, double p) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  long k = static_cast<long>(ceil(p / 100.0 * v.size())) - 1;
  k = std::max(0L, std::min(k, static_cast<long>(v.size()) - 1));
  return v[k];
}

// Relógio do dispositivo. O horário gravado é o de CHEGADA ao backend, que
// varia alguns segundos com a rede (intervalos de 2 a 18 s entre leituras que
// o ESP32 fez a exatos 10 s). O SDT usa o tempo entre amostras nas inclinações,
// então simular com o horário de chegada o faz divergir do firmware. Dentro de
// um período ligado, o relógio é o uptime_s do próprio ESP32; num reinício
// (uptime_s cai), continua pelo horário de chegada. Medido em 22/11/2026:
// com o horário de chegada, o SDT simulado enviou 262 mensagens contra 256 do
// firmware; com o uptime_s, 255 (a diferença restante é o estado inicial).
void deviceClock(std::vector<Row>& rows) {
  for (size_t i = 0; i < rows.size(); i++) {
    if (i == 0) {
      rows[i].devMs = rows[i].tMs;
    } else if (rows[i].t.uptime_s > rows[i - 1].t.uptime_s) {
      rows[i].devMs = rows[i - 1].devMs + (int64_t)(rows[i].t.uptime_s - rows[i - 1].t.uptime_s) * 1000;
    } else {
      rows[i].devMs = rows[i - 1].devMs + std::max<int64_t>(1, rows[i].tMs - rows[i - 1].tMs);
    }
  }
}

// --- Simulação ---------------------------------------------------------------

edge::EdgeSample edgeSample(const Telemetry& t) {
  return {static_cast<float>(t.pm25), t.hcho, static_cast<float>(t.voc_index), t.voc_index > 0,
          !t.pms_missing};
}

// Tempo relativo à primeira leitura, como o millis() do firmware.
uint32_t rel(const std::vector<Row>& rows, size_t i) {
  return static_cast<uint32_t>(rows[i].devMs - rows[0].devMs);
}

std::vector<Sent> simulate(const std::vector<Row>& rows, const Params& p) {
  std::vector<Sent> sent;
  if (p.mode == "bruto") {
    for (size_t i = 0; i < rows.size(); i++) sent.push_back({i, SendReason::kChange, 0});
    return sent;
  }
  const uint8_t confirm = static_cast<uint8_t>(p.confirm);
  if (p.mode == "deadband") {
    edge::DeadbandMode m(edge::DeadbandConfig{p.pm25, p.alpha, confirm, 0},
                         edge::DeadbandConfig{p.hcho, p.alpha, confirm, 0},
                         edge::DeadbandConfig{p.voc, p.alpha, confirm, 0}, p.heartbeatMs);
    for (size_t i = 0; i < rows.size(); i++) {
      const SendReason r = m.update(rel(rows, i), edgeSample(rows[i].t));
      if (r != SendReason::kNone) sent.push_back({i, r, 0});
    }
    return sent;
  }
  edge::SdtMode m(p.pm25, p.hcho, p.voc, p.heartbeatMs);
  for (size_t i = 0; i < rows.size(); i++) {
    const SendReason r = m.update(rel(rows, i), edgeSample(rows[i].t));
    if (r == SendReason::kNone) continue;
    if (m.pointIsPrevious() && i > 0) {
      sent.push_back({i - 1, r, static_cast<uint32_t>(rows[i].devMs - rows[i - 1].devMs)});
    } else {
      sent.push_back({i, r, 0});
    }
  }
  return sent;
}

// Tamanho de um PUBLISH MQTT 3.1.1 com QoS 0: cabeçalho fixo (1 byte + 1 a 4
// do comprimento restante) + 2 bytes do tamanho do tópico + tópico + payload.
size_t mqttPacketSize(size_t topicLen, size_t payloadLen) {
  const size_t remaining = 2 + topicLen + payloadLen;
  size_t lenBytes = 1;
  for (size_t r = remaining; r >= 128; r /= 128) lenBytes++;
  return 1 + lenBytes + remaining;
}

// Valor que o receptor enxerga no instante da amostra i, para um sensor.
// `points` são os índices enviados, em ordem. Uma mensagem com o sensor null
// (PMS sem leitura) avisa o receptor de que não há valor: nada é mantido
// depois dela, e o SDT não interpola através dela.
// Retorna false se não há valor (nada recebido ainda, ou o último era null).
bool reconstruct(const std::vector<Row>& rows, const std::vector<size_t>& points, bool linear,
                 const Sensor& s, size_t i, size_t& cursor, float& out) {
  while (cursor + 1 < points.size() && points[cursor + 1] <= i) cursor++;
  if (points.empty() || points[cursor] > i) return false;
  const size_t a = points[cursor];
  if (!s.valid(rows[a].t)) return false;
  const float va = s.get(rows[a].t);
  if (!linear || a == i || cursor + 1 >= points.size() || !s.valid(rows[points[cursor + 1]].t)) {
    out = va;  // deadband (ou SDT depois do último ponto): mantém o último
    return true;
  }
  const size_t b = points[cursor + 1];
  const double frac = static_cast<double>(rows[i].tMs - rows[a].tMs) / (rows[b].tMs - rows[a].tMs);
  out = static_cast<float>(va + (s.get(rows[b].t) - va) * frac);
  return true;
}

// Série que o receptor enxerga, amostra a amostra, para um sensor.
struct Series {
  std::vector<float> value;
  std::vector<char> ok;  // 0: sem valor (sensor inválido ou nada recebido ainda)
};

Series receivedSeries(const std::vector<Row>& rows, const std::vector<Sent>& sent, bool linear,
                      const Sensor& s) {
  std::vector<size_t> points;
  for (const Sent& x : sent) points.push_back(x.idx);
  std::sort(points.begin(), points.end());
  points.erase(std::unique(points.begin(), points.end()), points.end());

  Series out;
  out.value.assign(rows.size(), 0.0f);
  out.ok.assign(rows.size(), 0);
  size_t cursor = 0;
  for (size_t i = 0; i < rows.size(); i++) {
    if (!s.valid(rows[i].t)) continue;
    float v;
    if (!reconstruct(rows, points, linear, s, i, cursor, v)) continue;
    out.value[i] = v;
    out.ok[i] = 1;
  }
  return out;
}

struct Fidelity {
  double mae = 0, maxErr = 0;
  size_t n = 0;
};

Fidelity fidelity(const std::vector<Row>& rows, const Series& rx, const Sensor& s) {
  Fidelity f;
  for (size_t i = 0; i < rows.size(); i++) {
    if (!rx.ok[i]) continue;
    const double err = fabs(static_cast<double>(rx.value[i]) - s.get(rows[i].t));
    f.mae += err;
    if (err > f.maxErr) f.maxErr = err;
    f.n++;
  }
  if (f.n > 0) f.mae /= f.n;
  return f;
}

// --- Saída -------------------------------------------------------------------

std::string paramsLabel(const Params& p) {
  char buf[160];
  if (p.mode == "bruto") return "-";
  if (p.mode == "deadband") {
    snprintf(buf, sizeof(buf), "pm25=%g hcho=%g voc=%g alfa=%g conf=%d hb=%us", p.pm25, p.hcho, p.voc,
             p.alpha, p.confirm, p.heartbeatMs / 1000);
  } else {
    snprintf(buf, sizeof(buf), "E: pm25=%g hcho=%g voc=%g hb=%us", p.pm25, p.hcho, p.voc,
             p.heartbeatMs / 1000);
  }
  return buf;
}

std::vector<double> parseList(const char* s) {
  std::vector<double> out;
  std::string cur;
  for (const char* c = s;; c++) {
    if (*c == ',' || *c == '\0') {
      if (!cur.empty()) out.push_back(atof(cur.c_str()));
      cur.clear();
      if (*c == '\0') break;
    } else {
      cur += *c;
    }
  }
  return out;
}

void usage() {
  fprintf(stderr,
          "uso: simulador --leituras L.csv [--impressoes I.csv] [--ventilacoes V.csv]\n"
          "                [--saida DIR] [--id ID] [--prefixo P]\n"
          "                [--pm25 L] [--hcho L] [--voc L] [--alfa L] [--confirmacao L]\n"
          "                [--heartbeat L] [--margem MIN] [--congelado N]\n"
          "                [--base MIN] [--suave MIN] [--percentil P] [--z Z]\n"
          "  L = valor ou lista separada por virgula (ex.: --pm25 2,3,4,5)\n");
  exit(2);
}

}  // namespace

int main(int argc, char** argv) {
  const char* readingsPath = nullptr;
  const char* eventsPath = nullptr;
  const char* ventPath = nullptr;
  std::string outDir = ".";
  std::string deviceId = "esp32-XXXXXX";
  std::string topicPrefix = "esp32";  // MQTT_TOPIC_PREFIX (só conta no tamanho do tópico)
  // Valores padrão: os provisórios de config.h (config::edge).
  std::vector<double> pm25 = {5}, hcho = {0.01}, voc = {10}, alpha = {0.5}, confirm = {1}, hb = {600};
  double marginMin = 10;
  int frozenRun = 12;  // 2 min de leituras idênticas do PMS (0 = não procura)
  double baseMin = 30;  // PROVISÓRIO: minutos de linha de base antes da impressão
  double zMin = 3;      // PROVISÓRIO: piso do limiar de z
  double smoothMin = 5;   // PROVISÓRIO: média móvel (min) antes de comparar
  double pctile = 95;     // PROVISÓRIO: percentil do z nas janelas sem evento

  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (i + 1 >= argc) usage();
    const char* v = argv[++i];
    if (a == "--leituras") readingsPath = v;
    else if (a == "--impressoes") eventsPath = v;
    else if (a == "--ventilacoes") ventPath = v;
    else if (a == "--saida") outDir = v;
    else if (a == "--id") deviceId = v;
    else if (a == "--prefixo") topicPrefix = v;
    else if (a == "--pm25") pm25 = parseList(v);
    else if (a == "--hcho") hcho = parseList(v);
    else if (a == "--voc") voc = parseList(v);
    else if (a == "--alfa") alpha = parseList(v);
    else if (a == "--confirmacao") confirm = parseList(v);
    else if (a == "--heartbeat") hb = parseList(v);
    else if (a == "--margem") marginMin = atof(v);
    else if (a == "--congelado") frozenRun = atoi(v);
    else if (a == "--base") baseMin = atof(v);
    else if (a == "--z") zMin = atof(v);
    else if (a == "--suave") smoothMin = atof(v);
    else if (a == "--percentil") pctile = atof(v);
    else usage();
  }
  if (!readingsPath) usage();

  std::vector<Row> rows;
  if (!loadReadings(readingsPath, rows)) {
    fprintf(stderr, "não consegui ler %s\n", readingsPath);
    return 1;
  }
  deviceClock(rows);
  if (rows.size() < 2) {
    fprintf(stderr, "poucas leituras em %s (%zu)\n", readingsPath, rows.size());
    return 1;
  }
  std::vector<PrintEvent> events;
  if (eventsPath && !loadEvents(eventsPath, events)) {
    fprintf(stderr, "não consegui ler %s\n", eventsPath);
    return 1;
  }
  size_t pmsNull = 0;
  for (const Row& r : rows) pmsNull += r.t.pms_missing ? 1 : 0;
  const auto frozen = markFrozen(rows, frozenRun > 0 ? static_cast<size_t>(frozenRun) : 0);

  std::vector<Interval> vents;
  if (ventPath && !loadIntervals(ventPath, vents)) {
    fprintf(stderr, "não consegui ler %s\n", ventPath);
    return 1;
  }
  const int64_t spanMs = rows.back().devMs - rows.front().devMs;
  if (spanMs > 0xFFFFFFFFll) {
    fprintf(stderr, "período maior que 49 dias: divida em partes (--de/--ate)\n");
    return 1;
  }

  // Combinações: bruto (referência), deadband (todas) e SDT (sem alfa/confirmação).
  std::vector<Params> runs;
  runs.push_back({"bruto", 0, 0, 0, 1, 1, 0});
  std::set<std::tuple<double, double, double, double>> sdtSeen;
  for (double p : pm25)
    for (double h : hcho)
      for (double v : voc)
        for (double hbS : hb) {
          for (double al : alpha)
            for (double cf : confirm)
              runs.push_back({"deadband", (float)p, (float)h, (float)v, (float)al, (int)cf,
                              (uint32_t)(hbS * 1000)});
          if (sdtSeen.insert(std::make_tuple(p, h, v, hbS)).second)
            runs.push_back({"sdt", (float)p, (float)h, (float)v, 1, 1, (uint32_t)(hbS * 1000)});
        }

  // Efeito de cada impressão nos sensores (uma vez; não depende do modo).
  // level[e]: 2 = forte, 1 = fraco, 0 = não, -1 = sem base ou sem leituras.
  const std::string sensoresPath = outDir + "/impressoes_sensores.csv";
  FILE* sensOut = fopen(sensoresPath.c_str(), "w");
  if (!sensOut) {
    fprintf(stderr, "não consegui escrever em %s\n", outDir.c_str());
    return 1;
  }
  const int64_t baseMs = static_cast<int64_t>(baseMin * 60000);
  const int64_t marginMs = static_cast<int64_t>(marginMin * 60000);
  Smoothed smoothed[kNumEffect];
  for (int k = 0; k < kNumEffect; k++)
    smoothed[k] = smoothSignal(rows, kEffectSignals[k], static_cast<int64_t>(smoothMin * 60000));
  // Trechos que não servem de janela "sem evento".
  std::vector<Interval> busy;
  for (const PrintEvent& ev : events) busy.push_back({ev.startMs, ev.endMs + marginMs});
  for (const Interval& v : vents) busy.push_back(v);
  for (size_t i = 1; i < rows.size(); i++)
    if (rows[i].t.uptime_s < rows[i - 1].t.uptime_s) {
      const int64_t boot = rows[i].tMs - static_cast<int64_t>(rows[i].t.uptime_s) * 1000;
      busy.push_back({boot, boot + kAfterBootMs});
    }
  auto clean = [&](int64_t t0, int64_t t1) {
    for (const Interval& b : busy)
      if (b.startMs < t1 && b.endMs > t0) return false;
    return true;
  };

  fprintf(sensOut, "impressao,filamento,inicio_ms,fim_ms,ventilacao_min");
  for (const EffectSignal& sig : kEffectSignals)
    fprintf(sensOut, ",%s_base,%s_dp,%s_pico,%s_efeito,%s_z,%s_limiar", sig.name, sig.name, sig.name,
            sig.name, sig.name, sig.name);
  fprintf(sensOut, ",janelas_sem_evento,alarme_falso_fraco_ou_forte_pct,alarme_falso_forte_pct,"
                   "classificacao,sinais\n");
  std::vector<int> level(events.size(), -1);
  if (!events.empty())
    printf("Efeito nos sensores (media de %g min; base de %g min; limiar = percentil %g das janelas sem "
           "evento, minimo z %g; forte = 2+ sinais; PROVISORIO):\n",
           smoothMin, baseMin, pctile, zMin);
  static const char* kLevelName[] = {"nao", "fraco", "forte"};
  for (size_t e = 0; e < events.size(); e++) {
    const int64_t ws = events[e].startMs;
    const int64_t we = events[e].endMs + marginMs;
    const int64_t len = we - ws;

    // Distribuição do z em janelas sem evento de mesma duração.
    std::vector<double> nullZ[kNumEffect];
    std::vector<std::array<double, kNumEffect>> nullRows;
    for (int64_t t = rows.front().tMs + baseMs; t + len <= rows.back().tMs; t += kNullStepMs) {
      if (!clean(t - baseMs, t + len)) continue;
      std::array<double, kNumEffect> zs;
      bool all = true;
      for (int k = 0; k < kNumEffect && all; k++) {
        const Effect ef = effectAt(rows, smoothed[k], kEffectSignals[k], t - baseMs, t, t + len);
        all = ef.ok;
        zs[k] = ef.z;
      }
      if (!all) continue;
      nullRows.push_back(zs);
      for (int k = 0; k < kNumEffect; k++) nullZ[k].push_back(zs[k]);
    }
    double limiar[kNumEffect];
    for (int k = 0; k < kNumEffect; k++) limiar[k] = std::max(zMin, percentile(nullZ[k], pctile));
    size_t fp1 = 0, fp2 = 0;
    for (const auto& zs : nullRows) {
      int above = 0;
      for (int k = 0; k < kNumEffect; k++) above += zs[k] >= limiar[k];
      fp1 += above >= 1;
      fp2 += above >= 2;
    }
    const size_t nNull = nullRows.size();
    const double fp1Pct = nNull ? 100.0 * fp1 / nNull : 0, fp2Pct = nNull ? 100.0 * fp2 / nNull : 0;

    fprintf(sensOut, "%zu,\"%s\",%lld,%lld,%.1f", e + 1, events[e].filament.c_str(), (long long)ws,
            (long long)events[e].endMs, overlapMin(vents, ws, we));
    int above = 0;
    bool anyOk = false;
    std::string line, names;
    for (int k = 0; k < kNumEffect; k++) {
      const EffectSignal& sig = kEffectSignals[k];
      const Effect ef = effectAt(rows, smoothed[k], sig, ws - baseMs, ws, we);
      if (!ef.ok) {
        fprintf(sensOut, ",,,,,,%.2f", limiar[k]);
        line += std::string(" ") + sig.name + "=-";
        continue;
      }
      anyOk = true;
      fprintf(sensOut, ",%.4f,%.4f,%.4f,%.4f,%.2f,%.2f", ef.baseMean, ef.baseStd, ef.peak, ef.effect, ef.z,
              limiar[k]);
      char buf[80];
      snprintf(buf, sizeof(buf), " %s z=%.1f/%.1f", sig.name, ef.z, limiar[k]);
      line += buf;
      if (ef.z >= limiar[k]) {
        above++;
        if (!names.empty()) names += ";";
        names += sig.name;
      }
    }
    if (anyOk) level[e] = std::min(above, 2);
    fprintf(sensOut, ",%zu,%.1f,%.1f,%s,%s\n", nNull, fp1Pct, fp2Pct,
            level[e] < 0 ? "sem base" : kLevelName[level[e]], names.c_str());
    printf("  impressao %zu (%s):%s -> %s%s\n", e + 1, events[e].filament.c_str(), line.c_str(),
           level[e] < 0 ? "sem linha de base" : kLevelName[level[e]], names.empty() ? "" : (" (" + names + ")").c_str());
    printf("    %zu janelas sem evento%s; alarme falso nelas: forte %.0f%%, fraco ou forte %.0f%%\n", nNull,
           nNull < kMinNullWindows ? " (POUCOS DADOS: limiares instaveis)" : "", fp2Pct, fp1Pct);
  }
  fclose(sensOut);
  if (!events.empty()) printf("(sinal z=Z/L: z da impressao / limiar desse sinal)\n\n");

  const std::string resumoPath = outDir + "/resumo.csv";
  const std::string eventosPath = outDir + "/impressoes_resultado.csv";
  FILE* resumo = fopen(resumoPath.c_str(), "w");
  FILE* evOut = fopen(eventosPath.c_str(), "w");
  if (!resumo || !evOut) {
    fprintf(stderr, "não consegui escrever em %s\n", outDir.c_str());
    return 1;
  }
  fprintf(resumo,
          "modo,pm25,hcho,voc,alfa,confirmacao,heartbeat_s,mensagens,mensagens_pct,"
          "bytes_payload,bytes_payload_pct,bytes_mqtt,bytes_mqtt_pct,"
          "pm25_erro_medio,pm25_erro_max,hcho_erro_medio,hcho_erro_max,voc_erro_medio,voc_erro_max,"
          "impressoes,impressoes_detectadas,pm25_maior_perda_de_pico,atraso_medio_s,"
          "impressoes_sinal_forte,detectadas_sinal_forte,impressoes_sinal_fraco,detectadas_sinal_fraco\n");
  fprintf(evOut,
          "modo,parametros,impressao,filamento,inicio_ms,fim_ms,pm25_pico_bruto,pm25_pico_recebido,"
          "hcho_pico_bruto,hcho_pico_recebido,voc_pico_bruto,voc_pico_recebido,detectada,"
          "ventilacao_min,sinal_nos_sensores\n");

  const int64_t first = rows.front().tMs, last = rows.back().tMs;
  printf("Leituras: %zu (%.1f h), impressoes: %zu, ventilacoes: %zu, margem apos o fim: %g min\n",
         rows.size(), (last - first) / 3600000.0, events.size(), vents.size(), marginMin);
  printf("PMS sem leitura: %zu leituras null; %zu congeladas descartadas em %zu trecho(s)\n\n",
         pmsNull, frozen.first, frozen.second);
  printf("%-8s %-44s %8s %7s %7s %8s %8s %9s %9s %6s %7s\n", "modo", "parametros", "msgs", "%msgs",
         "%bytes", "PM2,5", "PM2,5", "HCHO", "VOC", "impr.", "forte");
  printf("%-8s %-44s %8s %7s %7s %8s %8s %9s %9s %6s %7s\n", "", "", "", "", "(MQTT)", "err.med",
         "err.max", "err.med", "err.med", "detec.", "detec.");

  double rawPayload = 0, rawMqtt = 0;
  size_t rawMsgs = 0;
  for (const Params& p : runs) {
    const std::vector<Sent> sent = simulate(rows, p);
    const std::string suffix = p.mode == "bruto" ? "" : "-" + p.mode;
    const size_t topicLen = topicPrefix.size() + 1 + deviceId.size() + suffix.size() + strlen("/state");

    double payloadBytes = 0, mqttBytes = 0, ageSum = 0;
    char buf[384];
    for (const Sent& s : sent) {
      Telemetry t = rows[s.idx].t;
      t.age_ms = s.ageMs;
      const int n = buildPayload(buf, sizeof(buf), t);
      payloadBytes += n > 0 ? n : 0;
      mqttBytes += mqttPacketSize(topicLen, n > 0 ? n : 0);
      ageSum += s.ageMs / 1000.0;
    }
    if (p.mode == "bruto") {
      rawMsgs = sent.size();
      rawPayload = payloadBytes;
      rawMqtt = mqttBytes;
    }

    const bool linear = p.mode == "sdt";
    Series rx[kNumSensors];
    Fidelity fid[kNumSensors];
    for (int k = 0; k < kNumSensors; k++) {
      rx[k] = receivedSeries(rows, sent, linear, kSensors[k]);
      fid[k] = fidelity(rows, rx[k], kSensors[k]);
    }

    // Impressões.
    int detected = 0, strong = 0, detStrong = 0, weak = 0, detWeak = 0;
    double worstPeakLoss = 0;
    const std::string label = paramsLabel(p);
    for (size_t e = 0; e < events.size(); e++) {
      const int64_t ws = events[e].startMs;
      const int64_t we = events[e].endMs + static_cast<int64_t>(marginMin * 60000);
      // Pico bruto x maior valor que o receptor viu durante a impressão (o
      // último valor recebido continua valendo enquanto nada novo chega).
      double rawPeak[kNumSensors] = {-1, -1, -1}, rxPeak[kNumSensors] = {-1, -1, -1};
      for (size_t i = 0; i < rows.size(); i++) {
        if (rows[i].tMs < ws || rows[i].tMs > we) continue;
        for (int k = 0; k < kNumSensors; k++) {
          if (kSensors[k].valid(rows[i].t))
            rawPeak[k] = std::max(rawPeak[k], (double)kSensors[k].get(rows[i].t));
          if (rx[k].ok[i]) rxPeak[k] = std::max(rxPeak[k], (double)rx[k].value[i]);
        }
      }
      // Detectada: houve ao menos um envio por mudança durante a impressão.
      bool det = false;
      for (const Sent& s : sent) {
        const int64_t t = rows[s.idx].tMs;
        if (t >= ws && t <= we && s.reason == SendReason::kChange) det = true;
      }
      if (rawPeak[0] < 0) continue;  // sem leituras durante a impressão
      if (det) detected++;
      if (level[e] == 2) { strong++; detStrong += det; }
      if (level[e] == 1) { weak++; detWeak += det; }
      const double loss = rawPeak[0] - std::max(rxPeak[0], 0.0);
      if (loss > worstPeakLoss) worstPeakLoss = loss;
      fprintf(evOut, "%s,\"%s\",%zu,\"%s\",%lld,%lld,%g,%g,%g,%g,%g,%g,%d,%.1f,%s\n", p.mode.c_str(),
              label.c_str(), e + 1, events[e].filament.c_str(), (long long)events[e].startMs,
              (long long)events[e].endMs, rawPeak[0], rxPeak[0], rawPeak[1], rxPeak[1],
              rawPeak[2], rxPeak[2], det ? 1 : 0, overlapMin(vents, ws, we),
              level[e] < 0 ? "sem base" : kLevelName[level[e]]);
    }
    int evaluated = 0;
    for (const PrintEvent& ev : events) {
      const int64_t we = ev.endMs + static_cast<int64_t>(marginMin * 60000);
      for (const Row& r : rows)
        if (r.tMs >= ev.startMs && r.tMs <= we) { evaluated++; break; }
    }

    const double pctMsgs = 100.0 * sent.size() / rawMsgs;
    const double pctPayload = 100.0 * payloadBytes / rawPayload;
    const double pctMqtt = 100.0 * mqttBytes / rawMqtt;
    const double meanAge = sent.empty() ? 0 : ageSum / sent.size();
    fprintf(resumo, "%s,%g,%g,%g,%g,%d,%u,%zu,%.2f,%.0f,%.2f,%.0f,%.2f,%.4f,%.4f,%.5f,%.5f,%.3f,%.3f,%d,%d,%.2f,%.2f,%d,%d,%d,%d\n",
            p.mode.c_str(), p.mode == "bruto" ? 0 : p.pm25, p.mode == "bruto" ? 0 : p.hcho,
            p.mode == "bruto" ? 0 : p.voc, p.mode == "deadband" ? p.alpha : 0,
            p.mode == "deadband" ? p.confirm : 0, p.heartbeatMs / 1000, sent.size(), pctMsgs,
            payloadBytes, pctPayload, mqttBytes, pctMqtt, fid[0].mae, fid[0].maxErr, fid[1].mae,
            fid[1].maxErr, fid[2].mae, fid[2].maxErr, evaluated, detected, worstPeakLoss, meanAge,
            strong, detStrong, weak, detWeak);

    char det[32], detSig[32];
    snprintf(det, sizeof(det), "%d/%d", detected, evaluated);
    snprintf(detSig, sizeof(detSig), "%d/%d", detStrong, strong);
    printf("%-8s %-44s %8zu %6.1f%% %6.1f%% %8.2f %8.1f %9.4f %9.1f %6s %7s\n", p.mode.c_str(),
           label.c_str(), sent.size(), pctMsgs, pctMqtt, fid[0].mae, fid[0].maxErr, fid[1].mae,
           fid[2].mae, events.empty() ? "-" : det, events.empty() ? "-" : detSig);
  }
  fclose(resumo);
  fclose(evOut);
  printf("\nTabelas completas: %s, %s e %s\n", resumoPath.c_str(), eventosPath.c_str(),
         sensoresPath.c_str());
  return 0;
}
