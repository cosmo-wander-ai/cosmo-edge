<template>
  <section v-loading="loading" class="diagnostics">
    <div class="diagnostic-toolbar">
      <el-select v-model="channelId" filterable :placeholder="t('videoHealth.choose')" :disabled="saving"
        :aria-label="t('videoHealth.choose')" @change="select">
        <el-option v-for="item in channels" :key="item.videoChannelId"
          :value="item.videoChannelId" :label="item.channelName">
          <span>{{ item.channelName }}</span>
          <small class="channel-code">{{ item.videoChannelId }}</small>
        </el-option>
      </el-select>
      <el-button :disabled="saving" @click="init">{{ t('videoHealth.refresh') }}</el-button>
    </div>
    <el-alert v-if="failed" type="warning" :closable="false" :title="t('videoHealth.failed')" />
    <el-empty v-if="!channels.length && !loading && !failed" :description="t('videoHealth.noInput')" />
    <div v-if="ready" class="columns">
      <section class="panel config">
        <h3>{{ t('videoHealth.config') }}</h3>
        <el-form label-position="top" :disabled="saving">
          <el-form-item v-if="isFile" :label="t('videoHealth.repeat')">
            <el-input-number v-model="form.repeat" :min="0" :max="100" :precision="0" />
            <small>{{ t('videoHealth.repeatHint') }}</small>
          </el-form-item>
          <el-form-item v-else :label="t('videoHealth.schedule')">
            <el-select v-model="form.schedule">
              <el-option v-for="item in schedules" :key="item.scheduleId" :value="item.scheduleId"
                :label="scheduleName(item.scheduleName)" />
            </el-select>
          </el-form-item>
          <el-form-item :label="t('videoHealth.sensitivity')">
            <el-select v-model="form.level">
              <el-option :value="3" :label="t('videoHealth.quick')" />
              <el-option :value="2" :label="t('videoHealth.normal')" />
              <el-option :value="1" :label="t('videoHealth.steady')" />
            </el-select>
          </el-form-item>
          <el-form-item :label="t('videoHealth.reference')">
            <el-switch v-model="form.reference" :aria-label="t('videoHealth.reference')" />
            <small v-if="form.reference" class="baseline-hint">{{ t('videoHealth.referenceHint') }}</small>
          </el-form-item>
          <div class="mask-title">{{ t('videoHealth.mask') }}</div>
          <div class="masks">
            <div class="mask-preview" aria-hidden="true">
              <div :style="{ height: form.top + '%' }" />
              <div :style="{ height: form.bottom + '%' }" />
            </div>
            <div class="numbers">
              <label v-for="side in ['top','bottom']" :key="side">
                <span>{{ t('videoHealth.' + side) }}</span>
                <el-input-number v-model="form[side]" :min="0" :max="30" :precision="0"
                  :aria-label="t('videoHealth.' + side)" size="small" /> %
              </label>
            </div>
          </div>
          <p>{{ t('videoHealth.hint') }}</p>
          <div class="buttons">
            <el-button type="primary" :loading="saving" :disabled="!valid" @click="apply(false)">
              {{ enabled ? t('videoHealth.save') : isFile ? t('videoHealth.replay') : t('videoHealth.start') }}
            </el-button>
            <el-button v-if="enabled" @click="apply(true)">{{ t('videoHealth.stop') }}</el-button>
          </div>
        </el-form>
      </section>
      <div class="results">
        <section class="panel">
          <header>
            <h3>{{ t('videoHealth.monitor') }}</h3>
            <el-tag :type="enabled ? 'primary' : 'info'" effect="plain">
              {{ enabled ? t('videoHealth.active') : t('videoHealth.off') }}
            </el-tag>
          </header>
          <div class="stats">
            <div><span>{{ t('videoHealth.source') }}</span><strong :class="streamTone">{{ streamLabel }}</strong></div>
            <div><span>{{ t('videoHealth.picture') }}</span><strong :class="pictureTone">{{ healthText(status?.picture) }}</strong></div>
            <div><span>{{ t('videoHealth.samples') }}</span><strong>{{ status?.samples ?? '—' }}</strong></div>
            <div><span>{{ t('videoHealth.last') }}</span><strong>{{ status?.lastSampleMs ? formatEventTime(status.lastSampleMs).slice(11) : '—' }}</strong></div>
            <template v-if="status?.referenceState && status.referenceState !== 'disabled'">
              <div><span>{{ t('videoHealth.baseline') }}</span><strong>{{ t('videoHealth.calibration.' + status.referenceState) }}</strong></div>
              <div><span>{{ t('videoHealth.detail') }}</span><strong>{{ ratio(status.detailRatio) }}</strong></div>
              <div><span>{{ t('videoHealth.frequency') }}</span><strong>{{ ratio(status.highFrequencyRatio) }}</strong></div>
              <div><span>{{ t('videoHealth.lost') }}</span><strong>{{ ratio(status.lostTextureFraction) }}</strong></div>
            </template>
          </div>
          <p>{{ !enabled && isFile ? t('videoHealth.replayHint') : t('videoHealth.automatic') }}</p>
        </section>
        <section class="panel history">
          <header>
            <h3>{{ t('videoHealth.timeline') }} <small>{{ t('videoHealth.recent') }}</small></h3>
            <router-link to="/eventQuery/alarmRecord">{{ t('videoHealth.record') }} ↗</router-link>
          </header>
          <el-table :data="history" :empty-text="t('videoHealth.empty')" max-height="340" row-key="id">
            <el-table-column :label="t('videoHealth.time')" min-width="166">
              <template #default="{ row }">{{ formatEventTime(row.timestamp) }}</template>
            </el-table-column>
            <el-table-column :label="t('videoHealth.reason')" min-width="120">
              <template #default="{ row }">{{ healthText(row.event.reason) }}</template>
            </el-table-column>
            <el-table-column :label="t('videoHealth.phase')" min-width="116">
              <template #default="{ row }">
                <el-tag :type="tagType(row.event.phase)" size="small">{{ healthText(row.event.phase) }}</el-tag>
              </template>
            </el-table-column>
            <el-table-column :label="t('videoHealth.duration')" min-width="90">
              <template #default="{ row }">{{ durationText(row.event) }}</template>
            </el-table-column>
          </el-table>
        </section>
      </div>
    </div>
  </section>
</template>

<script setup>
import { computed, getCurrentInstance, onMounted, onUnmounted, reactive, ref } from 'vue'
import { useRoute, useRouter } from 'vue-router'
import { t } from '@/i18n'
import { formatEventTime } from '../eventQuery/eventDisplay'
import { diagnosisEvent, diagnosisId, durationText, healthText, ratio } from './diagnostics'

const { proxy } = getCurrentInstance()
const api = proxy.$API
const route = useRoute()
const router = useRouter()
const channels = ref([])
const channelId = ref('')
const schedules = ref([])
const history = ref([])
const status = ref(null)
const enabled = ref(false)
const ready = ref(false)
const loading = ref(false)
const saving = ref(false)
const failed = ref(false)
const form = reactive({ reference: false, schedule: '', level: 2, top: 0, bottom: 0, repeat: 1 })
const selected = computed(() => channels.value.find(row => row.videoChannelId === channelId.value))
const isFile = computed(() => selected.value?.channelType === 3)
const valid = computed(() => form.schedule && [form.level, form.top, form.bottom].every(Number.isInteger)
  && (!isFile.value || Number.isInteger(form.repeat)))
const streamLabel = computed(() => status.value ? healthText(status.value.stream)
  : enabled.value ? t('videoHealth.paused') : t('videoHealth.idle'))
const tone = (value, ok) => !value || ['unknown', 'waiting', 'idle'].includes(value) ? '' : value === ok ? 'good' : 'bad'
const streamTone = computed(() => tone(status.value?.stream, 'progressing'))
const pictureTone = computed(() => tone(status.value?.picture, 'no_finding'))
const tagType = phase => phase === 'raised' ? 'danger' : phase === 'recovered' ? 'success' : 'info'
const scheduleName = name => {
  const key = { '全天候': 'boxOther.scheduleNameAllDay', '工作日': 'boxOther.scheduleNameWeekday', '周末工作': 'boxOther.scheduleNameWeekend' }[name]
  return key ? t(key) : name
}

let serial = 0
let timer
let original
let historyAt = 0
function cancel() {
  clearTimeout(timer)
  return ++serial
}

async function init() {
  const request = cancel()
  loading.value = true
  failed.value = ready.value = false
  try {
    const rows = []
    const templates = await api.queryTimeTemplatePage()
    for (let pageNum = 1; ; pageNum++) {
      const { resData } = await api.getChannelList({ pageNum, pageSize: 100 })
      if (request !== serial) return
      rows.push(...resData.rows)
      if (!resData.rows.length || rows.length >= resData.total || !resData.total) break
    }
    channels.value = rows
    schedules.value = templates.resData.rows
    const item = rows.find(row => row.videoChannelId === (channelId.value || route.query.channel))
      || rows.find(row => row.taskList?.some(task => String(task.algorithmId) === diagnosisId)) || rows[0]
    if (item) await select(item.videoChannelId)
  } catch {
    if (request === serial) failed.value = true
  } finally {
    if (request === serial) loading.value = false
  }
}

async function select(id) {
  const request = cancel()
  channelId.value = id
  loading.value = true
  failed.value = ready.value = false
  status.value = null
  history.value = []
  router.replace({ query: { ...route.query, tab: 'diagnostics', channel: id } })
  try {
    const { resData } = await api.selectConfigByAlgorithmId({ channelId: id, algorithmId: diagnosisId })
    if (request !== serial) return
    original = resData.taskConfig || {}
    const values = Object.fromEntries((original.params || []).map(item => [item.key, Number(item.value)]))
    form.reference = values['param.healthReference'] === 1
    form.level = values['param.healthSensitivity'] ?? 2
    form.top = values['param.healthMaskTop'] ?? 0
    form.bottom = values['param.healthMaskBottom'] ?? 0
    form.repeat = values['param.videoRepeatCount'] ?? 1
    form.schedule = resData.scheduleId || schedules.value[0]?.scheduleId
    enabled.value = Number(resData.taskEnableStatus) === 1
    ready.value = true
    await poll(request, true)
  } catch {
    if (request === serial) failed.value = true
  } finally {
    if (request === serial) loading.value = false
  }
}

async function poll(request, force = false) {
  const id = channelId.value
  try {
    const res = enabled.value ? await api.queryRunningDetail({ tasks: [id + '_' + diagnosisId] }, { silentError: true }) : null
    if (request !== serial) return
    const task = res?.resData.status?.find(row => row.channelId === id && String(row.algorithmId) === diagnosisId)
    const next = task?.actionStatus?.find(action => action.videoHealth)?.videoHealth
    const changed = status.value?.transitions !== next?.transitions
    status.value = next || null
    if (enabled.value && !next) {
      const { resData } = await api.selectConfigByAlgorithmId({ channelId: id, algorithmId: diagnosisId })
      if (request !== serial) return
      enabled.value = Number(resData.taskEnableStatus) === 1
    }
    if (force || changed || !enabled.value || failed.value || Date.now() - historyAt > 15000) {
      const { resData } = await api.boxQueryEvent({ videoChannelId: id, algorithmCodes: [diagnosisId],
        categorys: ['2', '3'], timeBegin: 0, timeEnd: Number.MAX_SAFE_INTEGER, pageNum: 1, pageSize: 20 })
      if (request !== serial) return
      historyAt = Date.now()
      history.value = resData.rows.map(row => ({ id: row.id, timestamp: row.timestamp, event: diagnosisEvent(row) }))
        .filter(row => row.event)
    }
    failed.value = false
  } catch {
    if (request === serial) {
      status.value = null
      failed.value = true
    }
  } finally {
    if (request === serial && enabled.value) timer = setTimeout(() => poll(request), 2000)
  }
}

async function apply(stop) {
  const request = cancel()
  saving.value = true
  const ids = { channelId: channelId.value, algorithmId: diagnosisId }
  try {
    if (stop) {
      await api.boxSwitchTask({ ...ids, switch: 0 })
    } else {
      const edits = { 'param.healthReference': Number(form.reference), 'param.healthSensitivity': form.level, 'param.healthMaskTop': form.top, 'param.healthMaskBottom': form.bottom }
      if (isFile.value) edits['param.videoRepeatCount'] = form.repeat
      const params = (original.params || []).filter(item => !(item.key in edits))
      for (const [key, value] of Object.entries(edits)) params.push({ key, value: String(value) })
      await api.saveOrUpdate({ ...ids, scheduleId: form.schedule, channelName: selected.value.channelName,
        taskConfig: { areas: [], shieldedAreas: [], ...original, params } })
    }
    if (request !== serial) return
    proxy.$message.success(stop ? t('videoHealth.stopped') : t('videoHealth.saved'))
    await select(channelId.value)
  } catch {
    if (request === serial) await poll(request, true)
  } finally {
    saving.value = false
  }
}

onMounted(init)
onUnmounted(cancel)
</script>

<style scoped lang="scss">
.diagnostics { color: var(--text-primary); padding: 4px 1px 16px; }
.diagnostic-toolbar, header, .masks, .numbers label, .buttons { display: flex; align-items: center; gap: 12px; }
.diagnostic-toolbar { margin-bottom: 16px; }
.diagnostic-toolbar .el-select { max-width: 440px; }
.channel-code { float: right; margin-left: 16px; color: var(--text-secondary); }
.columns { display: grid; grid-template-columns: minmax(330px, 360px) minmax(0, 1fr); gap: 16px; align-items: start; }
.panel { padding: 20px; background: var(--theme-surface, var(--el-bg-color)); border: 1px solid var(--border-color); border-radius: 10px; }
.results { display: grid; gap: 16px; min-width: 0; }
.results > * { min-width: 0; }
header { justify-content: space-between; margin-bottom: 16px; }
h3 { font-size: 16px; font-weight: 600; margin: 0; }
small, p, .stats span { font-size: 13px; color: var(--text-secondary); font-weight: 400; }
small { margin-left: 10px; }
.baseline-hint { width: 100%; margin-left: 0; line-height: 1.6; }
p { line-height: 1.65; margin: 12px 0 0; }
a { font-size: 14px; color: var(--primary-color); text-decoration: none; }
.config h3 { margin-bottom: 16px; }
.config :deep(.el-form-item) { margin-bottom: 14px; }
.mask-title { font-size: 14px; margin-bottom: 12px; }
.mask-preview { flex: 1; aspect-ratio: 16/10; display: flex; flex-direction: column; justify-content: space-between; border: 1px solid var(--el-color-primary-light-5); background: var(--el-color-primary-light-9); border-radius: 5px; overflow: hidden; }
.mask-preview div { background: repeating-linear-gradient(125deg,var(--el-color-primary-light-5) 0 3px,var(--el-color-primary-light-7) 3px 6px); }
.numbers label { justify-content: space-between; gap: 6px; font-size: 13px; }
.numbers label + label { margin-top: 9px; }
.numbers span { flex: 1; }
.numbers .el-input-number { width: 108px; }
.buttons { margin-top: 16px; flex-wrap: wrap; }
.buttons .el-button { margin: 0; }
.stats { display: grid; grid-template-columns: repeat(4,1fr); gap: 16px; background: var(--theme-surface-soft,var(--el-fill-color-light)); border-radius: 6px; padding: 16px; }
.stats strong { display: block; margin-top: 8px; font-size: 17px; font-weight: 600; font-variant-numeric: tabular-nums; }
.good { color: var(--el-color-success); }
.bad { color: var(--el-color-danger); }
@media (max-width: 1200px) { .stats { grid-template-columns: repeat(2,1fr); } }
@media (max-width: 1000px) { .columns { grid-template-columns: minmax(0,1fr); } .mask-preview { max-width: 128px; } }
</style>
