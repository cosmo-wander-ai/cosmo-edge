<template>
  <div class="alarm-record ui-admin-page event-console">
    <header class="event-heading">
      <div>
        <h1>{{ t('nav.eventCenter') }}</h1>
        <p>{{ t('nav.detectionAnalysis') }}</p>
      </div>
      <div class="event-heading-actions">
        <el-button @click="layaEventId = ''; layaVisible = true">{{ t('visualReview.title') }}</el-button>
        <el-button v-if="runMode != 1" class="ui-secondary-button" :loading="deleting"
          :disabled="!multipleSelections.length || deleting" @click="handleBatchDelete">{{ t('action.bulkDelete') }}</el-button>
        <EventMediaDownload :rows="tableData" :selected-ids="multipleSelections" :disabled="deleting" />
        <el-button @click="handleExport" :disabled="tableData.length === 0">{{ t('event.dataExport') }}</el-button>
      </div>
    </header>
    <LayaReviewDialog v-model="layaVisible" :event-id="layaEventId" />
    <TopBar ref="topBarRef" :dataSouce="topBarData" :formData="formData" :labelWidth="60" :defaultExpand="true" @search="searchList" />

    <div class="table-container">
      <div class="table-header">
        <span class="event-count">{{ t('event.recordCount', { n: pageData.total }) }}</span>
        <el-checkbox v-if="viewType === 'grid'" :model-value="allGridSelected"
          :indeterminate="someGridSelected" :disabled="!tableData.length || deleting"
          @change="handleGridSelectAll">{{ t('event.selectCurrentPage') }}</el-checkbox>
        <span v-if="multipleSelections.length">{{ t('event.selectedCount', { n: multipleSelections.length }) }}</span>
        <span v-if="viewType === 'grid'" class="event-evidence-hint">{{ t('event.fullImageHint') }}</span>
      </div>

      <!-- 列表视图 -->
      <el-table v-show="viewType === 'list'" ref="eventTableRef" :data="tableData" row-key="id" :header-cell-style="{background:'var(--theme-surface-soft, #fafafa)'}" style="width: 100%" @selection-change="handleSelectionChange">
        <el-table-column type="selection" width="55" :selectable="() => !deleting" />
        <el-table-column type="index" :index="getIndex" :label="t('field.no')" width="80" />
        <el-table-column :label="t('event.fullImage')" width="120">
          <template #default="{ row }">
            <el-image v-if="row.fullPicture" :src="row.fullPicture" fit="scale-down" style="width: 60px; height: 60px;cursor: pointer;" @click="handleImageView([row.fullPicture])" />
            <span v-else class="image-not-provided">{{ t('event.imageNotProvided') }}</span>
          </template>
        </el-table-column>
        <el-table-column :label="t('event.captureImage')" width="120">
          <template #default="{ row }">
            <el-image v-if="row.detectedPicture" :src="row.detectedPicture" fit="scale-down" style="width: 60px; height: 60px;cursor: pointer;" @click="handleImageView([row.detectedPicture])" />
            <span v-else class="image-not-provided">{{ t('event.imageNotProvided') }}</span>
          </template>
        </el-table-column>
        <el-table-column :label="t('event.alarmType')">
          <template #default="{ row }">
            {{ summaryText(row) ? t('videoHealth.title') : resolveResourceAlgorithmName(row) }}
            <div v-if="summaryText(row)" class="diagnosis-text">{{ summaryText(row) }}</div>
          </template>
        </el-table-column>
        <el-table-column prop="channelName" :label="t('field.channelName')" />
        <el-table-column prop="areaName" :label="t('event.areaName')" />
        <el-table-column :label="t('event.alarmTime')" min-width="130">
          <template #default="{ row }">
            {{ formatEventTime(row.timestamp) }}
          </template>
        </el-table-column>
        <el-table-column :label="t('event.uploadStatus')">
          <template #default="{ row }">
            <span :style="{color: row.reportStatus === 1 ? 'var(--theme-success, #67C23A)' : 'var(--theme-danger, #F56C6C)'}">
              {{ reportStatusText(row.reportStatus) }}
            </span>
          </template>
        </el-table-column>
        <el-table-column :label="t('field.actions')" fixed="right" :width="currentLocale === 'en-US' ? '320' : '260'">
          <template #default="{ row }">
            <div class="operation-btns">
              <el-button link class="ui-action ui-action-view" v-if="!summaryText(row)" @click="layaEventId = row.id; layaVisible = true">{{ t('visualReview.review') }}</el-button>
              <el-button link @click="detail = row" class="ui-action ui-action-view">{{ t('action.details') }}</el-button>
              <el-button link class="ui-action ui-action-upload" v-if="runMode != 1 && checkRuku(row)" @click="handleRuku(row)">{{ t('event.captureImageStorage') }}</el-button>
              <el-button v-if="row.video" link class="ui-action ui-action-play" @click="playVideo(row)">{{ t('event.videoPlayback') }}</el-button>
              <el-button v-if="runMode != 1" link style="color:red;" :disabled="deleting" @click="handleDelete(row)" class="ui-action ui-action-delete">{{ t('action.delete') }}</el-button>
            </div>
          </template>
        </el-table-column>
      </el-table>

      <!-- 网格视图 -->
      <div v-show="viewType === 'grid'" class="grid-view">
        <template v-if="tableData.length">
          <el-card v-for="item in tableData" :key="item.id" class="grid-item" :class="{'grid-item-selected': multipleSelections.includes(item.id)}">
            <div class="grid-content">
              <div class="grid-selection">
                <el-checkbox :model-value="multipleSelections.includes(item.id)" :aria-label="t('event.selectRecord')"
                  :disabled="deleting" @change="checked => handleGridSelect(checked, item)" />
              </div>
              <button v-if="item.fullPicture" class="event-image-button" type="button" :aria-label="t('event.fullImage')" @click="handleImageView([item.fullPicture])">
                <el-image :src="item.fullPicture" fit="contain" class="grid-image" />
              </button>
              <div v-else-if="summaryText(item)" class="grid-image image-not-provided diagnosis-text">{{ summaryText(item) }}</div>
              <div v-else class="grid-image image-not-provided">{{ t('event.imageNotProvided') }}</div>
              <div class="grid-info">
                <div class="event-card-heading">
                  <h3 :title="resolveResourceAlgorithmName(item)">{{ summaryText(item) ? t('videoHealth.title') : resolveResourceAlgorithmName(item) }}</h3>
                  <span class="event-report-status" :class="item.reportStatus === 1 ? 'is-uploaded' : 'is-pending'">
                    {{ reportStatusText(item.reportStatus) }}
                  </span>
                </div>
                <div class="event-location">
                  <span :title="`${t('field.channelName')}${localeColon}${item.channelName || '—'}`">{{ item.channelName || '—' }}</span>
                  <span :title="`${t('event.areaName')}${localeColon}${item.areaName || '—'}`">{{ item.areaName || '—' }}</span>
                </div>
                <time class="event-time" :title="t('event.alarmTime')">{{ formatEventTime(item.timestamp) }}</time>
              </div>
              <div class="grid-actions">
                <el-button link class="ui-action ui-action-edit" v-if="!summaryText(item)" @click="layaEventId = item.id; layaVisible = true">{{ t('visualReview.review') }}</el-button>
                <el-button link class="primary-text ui-action ui-action-view" @click="detail = item">{{ t('action.details') }}</el-button>
                <el-button link class="ui-action ui-action-upload" v-if="checkRuku(item)" @click="handleRuku(item)">{{ t('event.captureImageStorage') }}</el-button>
                <el-button link class="ui-action ui-action-play" v-if="item.video" @click="playVideo(item)">{{ t('event.videoPlayback') }}</el-button>
                <el-button v-if="runMode != 1" link class="danger-text ui-action ui-action-delete" :disabled="deleting" @click="handleDelete(item)">{{ t('action.delete') }}</el-button>
              </div>
            </div>
          </el-card>
        </template>
        <div v-else class="empty-block">
          <el-empty :description="t('common.noData')" />
        </div>
      </div>
    </div>

    <!-- 分页 -->
    <div class="pagination-container">
      <el-pagination @size-change="handleSizeChange" @current-change="handleCurrentChange" :disabled="deleting" :current-page="pageData.pageNum" :page-sizes="[10, 20, 50, 100]" :page-size="pageData.pageSize" :total="pageData.total" layout="total, sizes, prev, pager, next, jumper" />
    </div>

    <ruku-dialog v-model:visible="rukuDialogVisible" :rukuData="rukuData" />
    <detail-dialog :visible="!!detail" :detail-data="detail || {}" @update:visible="detail = null" />
    <video-frequency :visible="!!playback" v-bind="playback?.props" @update:visible="playback = null" />
  </div>
</template>

<script setup>
import EventMediaDownload from '../components/EventMediaDownload.vue'
import { ref, reactive, watch, onMounted, getCurrentInstance } from 'vue'
import LayaReviewDialog from '../components/LayaReviewDialog.vue'
import TopBar from '@/components/TopBar.vue'
import moment from 'moment'
import { summaryText } from '../../videoAccess/diagnostics'
import { eventProperty, formatEventTime } from '../eventDisplay'
import detailDialog from '../components/detailDialog.vue'
import videoFrequency from '@/components/videoPlaying265.vue'
import rukuDialog from '../components/rukuDialog.vue'
import { t, localeColon, currentLocale } from '@/i18n'
import { resolveResourceAlgorithmName } from '@/utils/i18nResource'
import { useEventDialogs, useEventFilters, useEventRecordPage } from '../useEventRecordPage'

const { proxy } = getCurrentInstance()
const { detail, playback, playVideo, closeRemoved } = useEventDialogs(proxy)
const categories = ['2', '3']
const { channelOptions, algorithmOptions } = useEventFilters(proxy.$API, categories)

const runMode = ref(0) // 0 单机版 1 联网版
const topBarRef = ref(null)
const viewType = ref('grid')
const tableData = ref([])
const layaVisible = ref(false)
const layaEventId = ref('')
const rukuDialogVisible = ref(false)
const rukuData = ref({})

const topBarData = reactive({
  formList: [
    {
      labelI18nKey: 'event.period',
      type: 'datetimerange',
      model: 'times',
      valueFormat: 'YYYY-MM-DD HH:mm:ss',
      clearable: false
    },
    {
      labelI18nKey: 'field.channelName',
      type: 'select',
      model: 'videoChannelName',
      filterable: true,
      dataList: channelOptions
    },
    {
      labelI18nKey: 'event.sceneTask',
      type: 'select',
      model: 'algorithmCode',
      filterable: true,
      dataList: algorithmOptions
    },
    {
      labelI18nKey: 'event.uploadStatus',
      type: 'select',
      model: 'reportStatus',
      filterable: true,
      dataList: [
        {
          labelI18nKey: 'common.all',
          value: ''
        },
        {
          labelI18nKey: 'event.notUploaded',
          value: 0
        },
        {
          labelI18nKey: 'event.uploaded',
          value: 1
        }
      ]
    }
  ]
})

const formData = reactive({
  times: null,
  videoChannelName: '',
  algorithmCode: '',
  reportStatus: ''
})

const pageData = reactive({
  pageNum: 1,
  pageSize: 10,
  total: 0
})

const reportStatusText = (status) => {
  return status === 1 ? t('event.uploaded') : t('event.notUploaded')
}

const { eventTableRef, selectedIds: multipleSelections, deleting, allGridSelected, someGridSelected,
  clearSelection, init, handleSelectionChange, handleGridSelect, handleGridSelectAll, handleSizeChange,
  handleCurrentChange, searchList, handleExport, handleDelete, handleBatchDelete, getIndex } = useEventRecordPage({
  proxy,
  pageData,
  tableData,
  isGrid: () => viewType.value === 'grid',
  buildQuery: () => ({
    timeBegin: moment(formData.times[0]).valueOf(),
    timeEnd: moment(formData.times[1]).valueOf(),
    pageNum: pageData.pageNum,
    pageSize: pageData.pageSize,
    algorithmCodes: formData.algorithmCode ? [formData.algorithmCode] : [],
    categorys: categories,
    videoChannelName: formData.videoChannelName || undefined,
    reportStatus:
      formData.reportStatus === '' ? undefined : formData.reportStatus
  }),
  onRemoved: ids => {
    closeRemoved(ids)
    if (ids.includes(rukuData.value?.id)) { rukuDialogVisible.value = false; rukuData.value = {} }
    if (ids.includes(layaEventId.value)) { layaVisible.value = false; layaEventId.value = '' }
  }
})

const checkRuku = (row) => {
  if (!row?.detectedPicture) return false
  const property = eventProperty(row.property)
  return property.workClothesRecognition || property.machineMaterial
}

const handleRuku = (row) => {
  rukuData.value = row
  rukuDialogVisible.value = true
}

const handleImgError = (e) => {
  e.target.src = new URL('@/assets/error-image.png', import.meta.url).href
}

const handleImageView = (images) => {
  const availableImages = images.filter((image) => typeof image === 'string' && image.trim())
  if (availableImages.length) proxy.$imgView(availableImages)
}

// 监听视图类型变化
watch(viewType, () => {
  clearSelection()
})

// 组件挂载
onMounted(() => {
  const startDate = moment().startOf('day').format('YYYY-MM-DD HH:mm:ss')
  const endDate = moment().endOf('day').format('YYYY-MM-DD HH:mm:ss')
  formData.times = [startDate, endDate]
  init()
})
</script>

<style lang="scss" scoped>
@use '../event-console.scss';

.event-console .table-container {
  padding: 0;
  border: 0;
  background: transparent;
}

.event-console .event-heading {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 12px;
}

.event-heading-actions {
  display: flex;
  flex-wrap: wrap;
  gap: 8px;
  :deep(.el-button + .el-button) { margin-left: 0; }
}

.event-console > :deep(.topBar-wrap.expanded) {
  display: flex;
  align-items: flex-end;
  height: auto !important;
  overflow: visible;
  padding: 12px 14px !important;
  gap: 12px;

  .form-search {
    display: grid;
    grid-template-columns: minmax(320px, 2.2fr) repeat(2, minmax(140px, 1.15fr)) minmax(110px, .8fr);
    align-items: end;
    gap: 12px;
  }
  .formDiv {
    display: flex;
    flex-direction: column;
    align-items: stretch;
    min-width: 0;
    margin: 0;
    gap: 7px;
  }
  .formTitle {
    width: auto;
    max-width: none;
    margin: 0;
    text-align: left;
    line-height: 18px;
  }
  .el-form, .el-formDate {
    width: 100% !important;
    min-width: 0;
    box-sizing: border-box;
  }
  .el-range-input { min-width: 0; font-size: 12px; }
  .btnBar { align-self: flex-end; padding: 0; }
}

.event-console .table-header {
  justify-content: flex-start;
  min-height: 20px;
  padding-bottom: 10px;
  gap: 14px;
  font-size: 13px;
}

.event-count { color: var(--text-secondary); font-variant-numeric: tabular-nums; }
.event-evidence-hint { color: var(--text-muted); }

.grid-view {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 10px;
  align-items: stretch;
}

.grid-item {
  min-width: 0;
  border-radius: 6px;
  box-shadow: none;

  &-selected { border-color: var(--primary-color); }

  :deep(.el-card__body) {
    height: 100%;
    padding: 8px 8px 0;
    box-sizing: border-box;
  }
}

.grid-content {
  display: flex;
  flex-direction: column;
  height: 100%;
  font-size: 13px;
}

.grid-selection {
  display: flex;
  justify-content: flex-end;
  height: 26px;
}

.grid-image {
  display: block;
  width: 100%;
  aspect-ratio: 16 / 9;
  flex: none;
  border-radius: 3px;
  background: var(--bg-subtle);
  cursor: pointer;
}

.event-image-button {
  display: block;
  width: 100%;
  padding: 0;
  border: 0;
  border-radius: 3px;
  background: none;
  cursor: pointer;
  &:focus-visible { outline: 2px solid var(--primary-color); outline-offset: 3px; }
}

.grid-info {
  flex: 1;
  padding: 8px 2px 6px;
}

.event-card-heading {
  display: flex;
  flex-wrap: wrap;
  align-items: baseline;
  gap: 4px 8px;
  margin-bottom: 4px;

  h3 {
    min-width: 0;
    flex: 1;
    margin: 0;
    color: var(--text-primary);
    font-size: 14px;
    line-height: 1.5;
    font-weight: 600;
    overflow-wrap: anywhere;
  }
}

.event-report-status {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  font-size: 12px;
  white-space: nowrap;

  &::before {
    content: '';
    width: 5px;
    height: 5px;
    border-radius: 50%;
    background: currentColor;
  }

  &.is-uploaded { color: var(--success-color); }
  &.is-pending { color: var(--text-secondary); }
}

.event-location {
  display: flex;
  align-items: baseline;
  gap: 8px;
  color: var(--text-secondary);
  font-size: 12px;
  line-height: 1.5;

  > span {
    min-width: 0;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  > span + span {
    padding-left: 8px;
    border-left: 1px solid var(--border-color);
  }
}

.event-time {
  display: block;
  margin-top: 2px;
  color: var(--text-secondary);
  font-size: 12px;
  font-variant-numeric: tabular-nums;
}

.grid-actions {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 2px 8px;
  min-height: 32px;
  padding: 3px 0;
  border-top: 1px solid var(--border-light);
}

.empty-block {
  grid-column: 1 / -1;
  display: grid;
  place-items: center;
  min-height: 260px;
  background: var(--bg-white);
  border: 1px solid var(--border-color);
  border-radius: 6px;
}

.image-not-provided {
  color: var(--el-text-color-secondary);
}

.grid-view .grid-item .grid-content .image-not-provided {
  display: flex;
  align-items: center;
  justify-content: center;
  background: var(--el-fill-color-light);
  cursor: default;
}

.operation-btns {
  display: flex;
  flex-wrap: wrap;
  gap: 3px 8px;
}

@media (max-width: 1399px) {
  .grid-view { grid-template-columns: repeat(3, minmax(0, 1fr)); }
  .event-console > :deep(.topBar-wrap.expanded) {
    flex-wrap: wrap;
    .form-search { flex-basis: 100%; }
    .btnBar { margin-left: auto; }
  }
}

@media (max-width: 1100px) {
  .grid-view { grid-template-columns: repeat(2, minmax(0, 1fr)); }
  .event-console > :deep(.topBar-wrap.expanded) .form-search {
    grid-template-columns: repeat(2, minmax(0, 1fr));
    .formDiv:first-child { grid-column: 1 / -1; }
  }
}

@media (max-width: 720px) {
  .grid-view { grid-template-columns: minmax(0, 1fr); }
  .event-console > :deep(.topBar-wrap.expanded) .form-search { grid-template-columns: minmax(0, 1fr); }
  .event-evidence-hint { display: none; }
}
.diagnosis-text { font-size: 14px; color: var(--text-primary); font-weight: 500; }
</style>
