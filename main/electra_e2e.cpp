#include "electra_e2e.h"

#if CONFIG_APP_ELECTRA_E2E_TEST || CONFIG_APP_ELECTRA_RECOVERY_PROBE

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

#include "electra_cloud/electra_cloud.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "production_ui.h"
#include "system_telemetry.h"
#include "ui_core/ui_action_queue.h"
#include "zone_core/zone_types.h"

namespace {

constexpr char kTag[] = "electra_e2e";
constexpr char kNamespace[] = "dev_e2e";
#if CONFIG_APP_ELECTRA_RECOVERY_PROBE
constexpr char kRunKey[] = "recovery_run";
#else
constexpr char kRunKey[] = "electra_run";
#endif
constexpr int64_t kReadyTimeoutUs = 120LL * 1000 * 1000;
constexpr int64_t kCommandTimeoutUs = 45LL * 1000 * 1000;
constexpr int64_t kMaximumTelemetryAgeUs = 75LL * 1000 * 1000;
constexpr uint32_t kCaptureAttachDelayMs = 30000;

#if CONFIG_APP_ELECTRA_E2E_TEST
static_assert(sizeof(CONFIG_APP_ELECTRA_E2E_TARGET_NAME) > 1,
              "armed Electra benchmark requires a non-empty local target");
static_assert(CONFIG_APP_ELECTRA_E2E_RUN_ID > 0,
              "armed Electra benchmark requires a positive run ID");
static_assert(CONFIG_NVS_ENCRYPTION,
              "armed Electra benchmark requires encrypted NVS");
static_assert(CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC,
              "armed Electra benchmark requires HMAC-protected NVS keys");

const char *BenchmarkVariant()
{
    return "production_persistent_https_adaptive_readback";
}

uint64_t ZoneIdentity(const char *id)
{
    uint64_t identity = 1469598103934665603ULL;
    for (const char *cursor = id; *cursor != '\0'; ++cursor) {
        identity ^= static_cast<uint8_t>(*cursor);
        identity *= 1099511628211ULL;
    }
    return identity == zone_core::kInvalidZoneId ? 1 : identity;
}

electra_cloud::TargetSelectionResult FindSelectedDevice(
    const electra_cloud::Snapshot &snapshot, int64_t now_us,
    std::size_t *index)
{
    std::array<electra_cloud::BenchmarkTargetCandidate,
               electra_cloud::kMaximumDevices> candidates{};
    for (std::size_t candidate = 0; candidate < snapshot.device_count;
         ++candidate) {
        candidates[candidate] = {
            snapshot.devices[candidate].name.data(),
            snapshot.devices[candidate].selected,
            snapshot.devices[candidate].telemetry_valid,
            snapshot.devices[candidate].online,
            snapshot.devices[candidate].telemetry_updated_us > 0 &&
                now_us >= static_cast<int64_t>(
                              snapshot.devices[candidate].telemetry_updated_us) &&
                now_us - static_cast<int64_t>(
                             snapshot.devices[candidate].telemetry_updated_us) <=
                    kMaximumTelemetryAgeUs,
            snapshot.devices[candidate].updating,
        };
    }
    return electra_cloud::SelectUniqueBenchmarkTarget(
        candidates.data(), snapshot.device_count,
        CONFIG_APP_ELECTRA_E2E_TARGET_NAME, index);
}

electra_cloud::TargetSelectionResult WaitUntilReady(std::size_t *device_index,
                                                     uint64_t *zone_id)
{
    const int64_t deadline = esp_timer_get_time() + kReadyTimeoutUs;
    electra_cloud::TargetSelectionResult last =
        electra_cloud::TargetSelectionResult::kMissing;
    while (esp_timer_get_time() < deadline) {
        const electra_cloud::Snapshot snapshot =
            electra_cloud::Manager::Instance().GetSnapshot();
        std::size_t index = 0;
        last = FindSelectedDevice(snapshot, esp_timer_get_time(), &index);
        if (last == electra_cloud::TargetSelectionResult::kDuplicate) {
            return last;
        }
        if (snapshot.state == electra_cloud::ProvisioningState::kReady &&
            last == electra_cloud::TargetSelectionResult::kReady) {
            *device_index = index;
            *zone_id = ZoneIdentity(snapshot.devices[index].id.data());
            return last;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    return last;
}

bool Inject(ui_core::UiActionType type, uint64_t zone_id, int32_t value,
            int64_t *enqueued_at_us)
{
    ui_core::UiAction action{};
    action.type = type;
    action.zone_id = zone_id;
    action.value = value;
    action.enqueued_at_us = esp_timer_get_time();
    if (enqueued_at_us != nullptr) *enqueued_at_us = action.enqueued_at_us;
    return ProductionUi_InjectDevelopmentAction(action) == ESP_OK;
}

bool RequestedStateMatches(const electra_cloud::Device &device,
                           ui_core::UiActionType type, int32_t value)
{
    if (!device.telemetry_valid || !device.online ||
        device.command_indeterminate) return false;
    switch (type) {
        case ui_core::UiActionType::kSetPower:
            return device.power == (value != 0);
        case ui_core::UiActionType::kSetMode:
            return value == 0 ? !device.power
                              : device.power && device.mode == value;
        case ui_core::UiActionType::kSetFan:
            return device.fan == value;
        case ui_core::UiActionType::kSetCoolingSetpoint:
        case ui_core::UiActionType::kSetHeatingSetpoint:
            return device.setpoint_centi_c == value;
        default:
            return false;
    }
}

void CaptureRuntimeEvidence(electra_cloud::CommandTiming *sample)
{
    sample->free_heap = static_cast<uint32_t>(
        heap_caps_get_free_size(MALLOC_CAP_8BIT));
    sample->minimum_heap = static_cast<uint32_t>(
        heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
    const auto block = static_cast<uint32_t>(
        heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    sample->largest_block = sample->completed_us ? std::min(block, sample->largest_block) : block;
    const uint32_t runner_stack = static_cast<uint32_t>(
        uxTaskGetStackHighWaterMark(nullptr));
    sample->runner_stack_high_water = runner_stack;
    const SystemTelemetrySnapshot system = SystemTelemetry_GetLatest();
    sample->reset_reason = system.reset_reason;
    sample->watchdog_enabled = system.task_watchdog_enabled;
    sample->watchdog_healthy = system.task_watchdog_healthy;
}

void LogHttpTiming(const char *step, const char *request,
                   const electra_cloud::HttpRequestTiming &timing)
{
    ESP_LOGI(kTag,
             "ELECTRA_BENCHMARK_HTTP step=%s request=%s attempted=%s opened=%s reused=%s clock_ms=%u init_ms=%u open_ms=%u write_ms=%u headers_ms=%u read_ms=%u total_ms=%u local_failed=%s transport_failed=%s response_rejected=%s",
             step, request, timing.attempted ? "yes" : "no",
             timing.connection_opened ? "yes" : "no",
             timing.connection_reused ? "yes" : "no", timing.clock_ms,
             timing.client_init_ms, timing.open_ms, timing.write_ms,
             timing.headers_ms, timing.read_ms, timing.total_ms,
             timing.local_failed ? "yes" : "no",
             timing.transport_failed ? "yes" : "no",
             timing.response_rejected ? "yes" : "no");
}

bool WaitForCompletion(uint64_t expected_zone_id,
                       ui_core::UiActionType type,
                       int32_t value, const char *step,
                       int64_t injected_at_us, uint32_t prior_sequence,
                       electra_cloud::CommandTiming *sample)
{
    const int64_t deadline = esp_timer_get_time() + kCommandTimeoutUs;
    while (esp_timer_get_time() < deadline) {
        const electra_cloud::Snapshot snapshot =
            electra_cloud::Manager::Instance().GetSnapshot();
        std::size_t current_index = snapshot.device_count;
        std::size_t matches = 0;
        for (std::size_t candidate = 0; candidate < snapshot.device_count;
             ++candidate) {
            if (!snapshot.devices[candidate].selected ||
                std::strcmp(snapshot.devices[candidate].name.data(),
                            CONFIG_APP_ELECTRA_E2E_TARGET_NAME) != 0) {
                continue;
            }
            current_index = candidate;
            ++matches;
        }
        if (matches != 1 || current_index >= snapshot.device_count) break;
        const electra_cloud::Device &device = snapshot.devices[current_index];
        if (ZoneIdentity(device.id.data()) != expected_zone_id) break;
        if (!device.updating &&
            snapshot.last_command_timing.sequence > prior_sequence &&
            snapshot.last_command_timing.action_enqueued_us ==
                static_cast<uint64_t>(injected_at_us)) {
            *sample = snapshot.last_command_timing;
            CaptureRuntimeEvidence(sample);
            const bool passed =
                sample->outcome == electra_cloud::CommandOutcome::kConfirmed &&
                sample->writes == 1 &&
                RequestedStateMatches(device, type, value);
            ESP_LOGI(kTag,
                     "ELECTRA_BENCHMARK_SAMPLE variant=%s run=%d step=%s outcome=%s queue_ms=%u validate_ms=%u ack_ms=%u readbacks=%u total_ms=%u requests=%u connections=%u reuses=%u reconnects=%u local_failures=%u transport_failures=%u response_rejections=%u free_heap=%u min_heap=%u largest_block=%u worker_stack_hwm=%u runner_stack_hwm=%u writes=%u watchdog=%s reset_reason=%d",
                     BenchmarkVariant(), CONFIG_APP_ELECTRA_E2E_RUN_ID, step,
                     electra_cloud::CommandOutcomeName(sample->outcome),
                     sample->queue_ms, sample->validate_ms,
                     sample->cloud_ack_ms,
                     static_cast<unsigned>(sample->readback_count),
                     sample->total_ms, sample->transport.request_count,
                     sample->transport.connection_count,
                     sample->transport.reuse_count,
                     sample->transport.reconnect_count,
                     sample->transport.local_failure_count,
                     sample->transport.transport_failure_count,
                     sample->transport.response_rejection_count,
                     sample->free_heap, sample->minimum_heap,
                     sample->largest_block, sample->worker_stack_high_water,
                     sample->runner_stack_high_water, sample->writes,
                     sample->watchdog_enabled
                         ? (sample->watchdog_healthy ? "healthy" : "unhealthy")
                         : "disabled",
                     static_cast<int>(sample->reset_reason));
            LogHttpTiming(step, "validation", sample->validation_http);
            LogHttpTiming(step, "command", sample->command_http);
            for (std::size_t readback = 0;
                 readback < sample->readback_count &&
                 readback < sample->readback_http.size(); ++readback) {
                char request[16] = {};
                std::snprintf(request, sizeof(request), "readback_%u",
                              static_cast<unsigned>(readback + 1));
                ESP_LOGI(kTag, "READBACK step=%s request=%s elapsed_after_ack_ms=%u",
                         step, request, sample->readback_elapsed_ms[readback]);
                LogHttpTiming(step, request, sample->readback_http[readback]);
            }
            return passed;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    sample->outcome = electra_cloud::CommandOutcome::kError;
    sample->total_ms = static_cast<uint32_t>(
        (esp_timer_get_time() - injected_at_us) / 1000);
    CaptureRuntimeEvidence(sample);
    ESP_LOGE(kTag, "ELECTRA_E2E step=%s result=TIMEOUT", step);
    return false;
}

#endif

class NvsRunIdStore final : public electra_cloud::RunIdStore {
public:
    NvsRunIdStore()
    {
        opened_ = nvs_open(kNamespace, NVS_READWRITE, &handle_) == ESP_OK;
    }
    ~NvsRunIdStore() override
    {
        if (opened_) nvs_close(handle_);
    }

    electra_cloud::RunIdReadResult Read(int32_t *value) override
    {
        if (!opened_) return electra_cloud::RunIdReadResult::kError;
        const esp_err_t result = nvs_get_i32(handle_, kRunKey, value);
        if (result == ESP_OK) return electra_cloud::RunIdReadResult::kValue;
        if (result == ESP_ERR_NVS_NOT_FOUND) {
            return electra_cloud::RunIdReadResult::kMissing;
        }
        if (result == ESP_ERR_NVS_TYPE_MISMATCH ||
            result == ESP_ERR_NVS_INVALID_LENGTH) {
            return electra_cloud::RunIdReadResult::kCorrupt;
        }
        return electra_cloud::RunIdReadResult::kError;
    }
    bool Write(int32_t value) override
    {
        return opened_ && nvs_set_i32(handle_, kRunKey, value) == ESP_OK;
    }
    bool Commit() override
    {
        return opened_ && nvs_commit(handle_) == ESP_OK;
    }

private:
    nvs_handle_t handle_ = 0;
    bool opened_ = false;
};

#if CONFIG_APP_ELECTRA_RECOVERY_PROBE
void Runner(void *)
{
    vTaskDelay(pdMS_TO_TICKS(kCaptureAttachDelayMs));
    auto &manager = electra_cloud::Manager::Instance();
    const auto deadline = esp_timer_get_time() + kReadyTimeoutUs;
    bool queued = false;
    while (esp_timer_get_time() < deadline) {
        if (manager.GetSnapshot().state == electra_cloud::ProvisioningState::kReady) {
            NvsRunIdStore store;
            queued = electra_cloud::ClaimBenchmarkRun(&store, CONFIG_APP_ELECTRA_RECOVERY_RUN_ID)
                         == electra_cloud::RunClaimResult::kClaimed &&
                     manager.QueueRecovery() == ESP_OK;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    if (!queued) ESP_LOGE(kTag, "RECOVERY result=FAIL reason=preflight");
    vTaskDelete(nullptr);
}
#else
void Runner(void *)
{
    vTaskDelay(pdMS_TO_TICKS(kCaptureAttachDelayMs));
    std::size_t device_index = 0;
    uint64_t zone_id = 0;
    const electra_cloud::TargetSelectionResult target_result =
        WaitUntilReady(&device_index, &zone_id);
    if (target_result != electra_cloud::TargetSelectionResult::kReady) {
        ESP_LOGE(kTag, "ELECTRA_E2E result=FAIL reason=target_preflight code=%u",
                 static_cast<unsigned>(target_result));
        vTaskDelete(nullptr);
        return;
    }

    constexpr std::size_t kConfiguredSamples =
        CONFIG_APP_ELECTRA_BENCHMARK_SAMPLE_COUNT;
    constexpr std::size_t kSampleTarget =
        kConfiguredSamples % 2 == 0 ? kConfiguredSamples
                                   : kConfiguredSamples - 1;
    const electra_cloud::Snapshot initial =
        electra_cloud::Manager::Instance().GetSnapshot();
    std::size_t verified_index = initial.device_count;
    const electra_cloud::TargetSelectionResult verified_target =
        FindSelectedDevice(initial, esp_timer_get_time(), &verified_index);
    const bool same_target =
        verified_target == electra_cloud::TargetSelectionResult::kReady &&
        verified_index < initial.device_count &&
        ZoneIdentity(initial.devices[verified_index].id.data()) == zone_id;
    electra_cloud::BenchmarkCommand preflight_command{};
    const bool safe_initial_values = same_target &&
        electra_cloud::BuildBenchmarkMatrixCommand(
            0, initial.devices[verified_index].fan,
            initial.devices[verified_index].setpoint_centi_c,
            &preflight_command);
    auto *samples = safe_initial_values ? new (std::nothrow)
        electra_cloud::CommandTiming[kSampleTarget]{} : nullptr;
    const bool allocation_succeeded = samples != nullptr;

    if (!allocation_succeeded || !safe_initial_values) {
        ESP_LOGE(kTag,
                 "ELECTRA_E2E result=FAIL reason=final_preflight allocation=%s target=%s values=%s",
                 allocation_succeeded ? "ok" : "failed",
                 same_target ? "ready" : "not_ready",
                 safe_initial_values ? "safe" : "unsafe");
        delete[] samples;
        vTaskDelete(nullptr);
        return;
    }
    device_index = verified_index;
    const electra_cloud::Device initial_device = initial.devices[device_index];
    NvsRunIdStore store;
    const electra_cloud::RunClaimResult claim_result =
        electra_cloud::ClaimBenchmarkRun(
            &store, CONFIG_APP_ELECTRA_E2E_RUN_ID);
    if (!electra_cloud::BenchmarkWritesMayBegin(
            verified_target, allocation_succeeded, claim_result)) {
        ESP_LOGE(kTag,
                 "ELECTRA_E2E result=FAIL reason=write_gate allocation=%s claim=%u",
                 allocation_succeeded ? "ok" : "failed",
                 static_cast<unsigned>(claim_result));
        delete[] samples;
        vTaskDelete(nullptr);
        return;
    }

    const uint32_t initial_free_heap = static_cast<uint32_t>(
        heap_caps_get_free_size(MALLOC_CAP_8BIT));
    electra_cloud::BenchmarkSafetyLedger safety(initial_device.power);
    std::size_t completed_samples = 0;
    bool matrix_ok = true;
    for (std::size_t index = 0; index < kSampleTarget; ++index) {
        if (!safety.CanSendMatrixCommand()) break;
        electra_cloud::BenchmarkCommand command{};
        if (!electra_cloud::BuildBenchmarkMatrixCommand(
                index, initial_device.fan, initial_device.setpoint_centi_c,
                &command)) {
            matrix_ok = false;
            break;
        }
        const ui_core::UiActionType type =
            command.kind == electra_cloud::BenchmarkCommandKind::kSetFan
                ? ui_core::UiActionType::kSetFan
                : ui_core::UiActionType::kSetCoolingSetpoint;
        char step[24] = {};
        std::snprintf(step, sizeof(step), "command_%02u",
                      static_cast<unsigned>(index + 1));
        const uint32_t prior_sequence =
            electra_cloud::Manager::Instance().GetSnapshot()
                .last_command_timing.sequence;
        int64_t injected_at_us = 0;
        const bool queued = Inject(type, zone_id, command.value,
                                   &injected_at_us);
        if (!queued) {
            samples[index].outcome = electra_cloud::CommandOutcome::kError;
            CaptureRuntimeEvidence(&samples[index]);
        }
        const bool passed = queued && WaitForCompletion(
            zone_id, type, command.value, step, injected_at_us,
            prior_sequence, &samples[index]);
        ++completed_samples;
        safety.RecordMatrixOutcome(samples[index].outcome);
        if (!passed) {
            matrix_ok = false;
            ESP_LOGE(kTag,
                     "ELECTRA_E2E matrix stopped; no inverse field command will be sent");
            break;
        }
    }

    bool off_ok = !initial_device.power;
    if (safety.TakeFinalPowerOff()) {
        electra_cloud::CommandTiming off_sample{};
        const uint32_t prior_sequence =
            electra_cloud::Manager::Instance().GetSnapshot()
                .last_command_timing.sequence;
        int64_t injected_at_us = 0;
        const bool queued = Inject(ui_core::UiActionType::kSetPower, zone_id,
                                   0, &injected_at_us);
        off_ok = queued && WaitForCompletion(
            zone_id, ui_core::UiActionType::kSetPower, 0, "safety_off",
            injected_at_us, prior_sequence, &off_sample);
    }

    vTaskDelay(pdMS_TO_TICKS(10000));
    const electra_cloud::BenchmarkSummary summary =
        electra_cloud::SummarizeBenchmark(samples, completed_samples);
    const uint32_t final_free_heap = static_cast<uint32_t>(
        heap_caps_get_free_size(MALLOC_CAP_8BIT));
    const int64_t heap_delta = static_cast<int64_t>(final_free_heap) -
                               static_cast<int64_t>(initial_free_heap);
    ESP_LOGI(kTag,
             "ELECTRA_BENCHMARK_SUMMARY variant=%s samples=%u target=%u confirmed=%u indeterminate=%u errors=%u requests=%u connections=%u reuses=%u reconnects=%u local_failures=%u transport_failures=%u response_rejections=%u watchdog_unhealthy=%u median_queue_ms=%u median_ack_ms=%u median_total_ms=%u p90_total_ms=%u max_total_ms=%u initial_free_heap=%u final_free_heap=%u heap_delta=%lld min_heap=%u min_largest_block=%u min_worker_stack_hwm=%u min_runner_stack_hwm=%u writes=%u final_largest_block=%u observation_ms=10000",
             BenchmarkVariant(), static_cast<unsigned>(summary.sample_count),
             static_cast<unsigned>(kSampleTarget),
             static_cast<unsigned>(summary.confirmed_count),
             static_cast<unsigned>(summary.indeterminate_count),
             static_cast<unsigned>(summary.error_count),
             summary.transport.request_count,
             summary.transport.connection_count,
             summary.transport.reuse_count,
             summary.transport.reconnect_count,
             summary.transport.local_failure_count,
             summary.transport.transport_failure_count,
             summary.transport.response_rejection_count,
             summary.watchdog_unhealthy_count, summary.median_queue_ms,
             summary.median_cloud_ack_ms, summary.median_total_ms,
             summary.p90_total_ms, summary.maximum_total_ms,
             initial_free_heap, final_free_heap,
             static_cast<long long>(heap_delta), summary.minimum_heap,
             summary.minimum_largest_block,
             summary.minimum_worker_stack_high_water, summary.minimum_runner_stack_high_water,
             summary.writes, static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    const bool clean = matrix_ok && completed_samples == kSampleTarget &&
        summary.confirmed_count == kSampleTarget && summary.writes == kSampleTarget &&
        !summary.transport.local_failure_count && !summary.transport.transport_failure_count &&
        !summary.transport.response_rejection_count && !summary.watchdog_unhealthy_count &&
        summary.indeterminate_count == 0 && summary.error_count == 0;
    ESP_LOGI(kTag, "ELECTRA_E2E result=%s matrix=%s off=%s",
             clean && off_ok ? "PASS" : "FAIL",
             clean ? "PASS" : "FAIL", off_ok ? "PASS" : "FAIL");
    if (!off_ok) {
        ESP_LOGE(kTag,
                 "ELECTRA_E2E physical state is not confirmed Off; shut down manually");
    }
    delete[] samples;
    vTaskDelete(nullptr);
}

#endif
}  // namespace

esp_err_t ElectraE2e_Start()
{
    return xTaskCreate(Runner, "electra_e2e", 16384, nullptr, 3, nullptr) ==
                   pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

#else

esp_err_t ElectraE2e_Start()
{
    return ESP_ERR_NOT_SUPPORTED;
}

#endif
