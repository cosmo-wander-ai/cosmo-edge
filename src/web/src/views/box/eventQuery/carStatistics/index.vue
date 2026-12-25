<template>
  <div class="alarm-record ui-admin-page event-console">
    <header class="event-heading">
      <h1>{{ t('nav.vehicleAnalysis') }}</h1>
      <p>{{ t('nav.eventCenter') }}</p>
    </header>
    <TopBar 
      ref="topBarRef" 
      :dataSouce="topBarData" 
      :formData="formData" 
      :labelWidth="60" 
      @search="searchList" 
    />
    
    <div class="table-container">
      <div class="table-header">
        <div class="table-tools">
          <el-button
            v-if="runMode != 1" 
            type="primary" 
            size="small" 
            @click="handleBatchDelete"
            :loading="deleting"
            :disabled="multipleSelections.length === 0 || deleting"
           class="ui-secondary-button">
            {{ t('action.bulkDelete') }}
          </el-button>
          <EventMediaDownload :rows="tableData" :selected-ids="multipleSelections" :disabled="deleting" size="small" />
          <span v-if="multipleSelections.length">{{ t('event.selectedCount', { n: multipleSelections.length }) }}</span>
          <el-button 
            type="primary" 
            size="small" 
            @click="handleExport"
            :disabled="tableData.length === 0"
           class="ui-secondary-button">
            {{ t('event.dataExport') }}
          </el-button>
        </div>
      </div>

      <!-- 列表视图 -->
      <el-table 
        ref="eventTableRef"
        :data="tableData" 
        row-key="id"
        :header-cell-style="{ background: 'var(--theme-surface-soft, #fafafa)' }"
        style="width: 100%"
        @selection-change="handleSelectionChange"
      >
        <el-table-column type="selection" min-width="55" :selectable="() => !deleting" />
        <el-table-column type="index" :index="getIndex" :label="t('field.no')" width="80" />
        <el-table-column prop="plateNumber" :label="t('event.vehiclePlateNumber')" min-width="100px">
          <template #default="{ row }">
            {{ vehicleValue(row, 'plate') }}
          </template>
        </el-table-column>
        <el-table-column :label="t('event.vehiclePlatePhoto')" width="100">
          <template #default="{ row }">
            <el-image 
              v-if="row.detectedPicture"
              :src="row.detectedPicture" 
              fit="scale-down"
              style="width: 60px; height: 60px;cursor: pointer;" 
              @click="handleImageClick(row, 'detected')"
              @error="handleImgError($event, row, 'detected')" 
              :key="row.id + '_detected'"
            />
          </template>
        </el-table-column>
        <el-table-column :label="t('event.fullImage')" width="120">
          <template #default="{ row }">
            <el-image 
              v-if="row.fullPicture"
              :src="row.fullPicture" 
              fit="scale-down" 
              style="width: 60px; height: 60px;cursor: pointer;"
              @click="handleImageClick(row, 'full')" 
              @error="handleImgError($event, row, 'full')"
              :key="row.id + '_full'"
            />
          </template>
        </el-table-column>
        <el-table-column :label="t('event.vehicleType')" width="100">
          <template #default="{ row }">
            {{ vehicleValue(row, 'vehicleClass') }}
          </template>
        </el-table-column>
        <el-table-column :label="t('event.vehiclePlateColor')" width="110">
          <template #default="{ row }">
            {{ vehicleValue(row, 'plateColor') }}
          </template>
        </el-table-column>
        <el-table-column :label="t('event.vehicleBodyColor')" width="110">
          <template #default="{ row }">
            {{ vehicleValue(row, 'vehicleColor') }}
          </template>
        </el-table-column>
        <el-table-column :label="t('event.vehicleOrientation')" width="110">
          <template #default="{ row }">
            {{ vehicleValue(row, 'orientation') }}
          </template>
        </el-table-column>
        <el-table-column :label="t('event.enterTime')" min-width="155">
          <template #default="{ row }">
            {{ vehicleValue(row, 'inAreaTime') }}
          </template>
        </el-table-column>
        <el-table-column :label="t('event.leaveTime')" min-width="155">
          <template #default="{ row }">
            {{ vehicleValue(row, 'outAreaTime') }}
          </template>
        </el-table-column>
        <el-table-column prop="channelName" :label="t('field.channelName')" width="110"/>
        <el-table-column :label="t('event.captureTime')" min-width="155">
          <template #default="{ row }">
            {{ formatEventTime(row.timestamp) }}
          </template>
        </el-table-column>
        <el-table-column :label="t('field.status')" width="90">
          <template #default="{ row }">
            <span :style="{ color: row.reportStatus === 1 ? 'var(--theme-success, #67C23A)' : 'var(--theme-danger, #F56C6C)' }">
              {{ row.reportStatus === 1 ? t('event.uploaded') : t('event.notUploaded') }}
            </span>
          </template>
        </el-table-column>
        <el-table-column :label="t('field.actions')" fixed="right" min-width="220">
          <template #default="{ row }">
            <div class="operation-tools">
              <el-button link class="primary-text ui-action ui-action-view" @click="detail = row">{{ t('action.details') }}</el-button>
              <el-button link class="primary-text ui-action ui-action-play" v-if="row.video" @click="playVideo(row)">{{ t('event.videoPlayback') }}</el-button>
              <el-button link class="danger-text ui-action ui-action-delete" v-if="runMode != 1" :disabled="deleting" @click="handleDelete(row)">{{ t('action.delete') }}</el-button>
            </div>
          </template>
        </el-table-column>
      </el-table>

      <!-- 分页 -->
      <div class="pagination-container">
        <el-pagination 
          @size-change="handleSizeChange" 
          @current-change="handleCurrentChange"
          :disabled="deleting"
          :current-page="pageData.pageNum" 
          :page-sizes="[10, 20, 50, 100]" 
          :page-size="pageData.pageSize"
          :total="pageData.total" 
          layout="total, sizes, prev, pager, next, jumper"
        />
      </div>
    </div>

    <car-detail-dialog :visible="!!detail" :detail-data="detail || {}" :vehicle-dict-map="vehicleDictMap" @update:visible="detail = null" />
    <video-frequency :visible="!!playback" v-bind="playback?.props" @update:visible="playback = null" />
  </div>
</template>

<script setup>
import EventMediaDownload from '../components/EventMediaDownload.vue'
import { ref, reactive, onMounted, getCurrentInstance } from 'vue'
import TopBar from '@/components/TopBar.vue'
import moment from 'moment'
import { eventProperty, formatEventTime, vehicleField } from '../eventDisplay'
import videoFrequency from '@/components/videoPlaying265.vue'
import CarDetailDialog from '../components/carDetailDialog.vue'
import { t } from '@/i18n'
import { useEventDialogs, useEventFilters, useEventRecordPage } from '../useEventRecordPage'

const { proxy } = getCurrentInstance()
const { detail, playback, playVideo, closeRemoved } = useEventDialogs(proxy)
const { channelOptions } = useEventFilters(proxy.$API)

const runMode = ref(0)
const topBarRef = ref(null)
const tableData = ref([])
const vehicleDictMap = ref({})

const topBarData = reactive({
  formList: [
    {
      labelI18nKey: 'common.date',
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
      labelI18nKey: 'event.vehiclePlateNumber',
      model: 'propStr'
    },
    {
      labelI18nKey: 'event.vehiclePlateColor',
      type: 'select',
      model: 'propRelatedColor',
      dataList: []
    },
    {
      labelI18nKey: 'event.vehicleBodyColor',
      type: 'select',
      model: 'propColor',
      dataList: []
    },
    {
      labelI18nKey: 'event.vehicleType',
      type: 'select',
      model: 'propType',
      dataList: []
    },
    {
      labelI18nKey: 'event.vehicleOrientation',
      type: 'select',
      model: 'propDirection',
      dataList: []
    },
    {
      labelI18nKey: 'field.status',
      type: 'select',
      model: 'reportStatus',
      clearable: false,
      filterable: true,
      dataList: [
        { labelI18nKey: 'common.all', value: '' },
        { labelI18nKey: 'event.notUploaded', value: 0 },
        { labelI18nKey: 'event.uploaded', value: 1 }
      ]
    }
  ]
})

const formData = reactive({
  times: null,
  videoChannelName: '',
  algorithmCode: '',
  reportStatus: '',
  propStr: '',
  propRelatedColor: '',
  propColor: '',
  propType: '',
  propDirection: ''
})

const pageData = reactive({
  pageNum: 1,
  pageSize: 10,
  total: 0
})

const getCarDict = () => {
  const params = {
    keys: ['vehiclecolor', 'vehicleplatecolor', 'vehicleclass', 'vehicleorientation']
  }
  proxy.$API.getCarDict(params).then((res) => {
    const { resData } = res
    const dictList = resData.infos || []

    const dictMap = {}
    dictList.forEach((item) => {
      if (item && item.key && item.infos) {
        dictMap[item.key] = item.infos.map((info) => ({
          label: info.key,
          value: info.value
        }))
      }
    })

    if (dictMap.vehicleplatecolor) {
      topBarData.formList[3].dataList = [
        { labelI18nKey: 'common.all', value: '' },
        ...dictMap.vehicleplatecolor
      ]
    }

    if (dictMap.vehiclecolor) {
      topBarData.formList[4].dataList = [
        { labelI18nKey: 'common.all', value: '' },
        ...dictMap.vehiclecolor
      ]
    }

    if (dictMap.vehicleclass) {
      topBarData.formList[5].dataList = [
        { labelI18nKey: 'common.all', value: '' },
        ...dictMap.vehicleclass
      ]
    }

    if (dictMap.vehicleorientation) {
      topBarData.formList[6].dataList = [
        { labelI18nKey: 'common.all', value: '' },
        ...dictMap.vehicleorientation
      ]
    }
    
    vehicleDictMap.value = dictMap
  })
}

const { eventTableRef, selectedIds: multipleSelections, deleting, init, handleSelectionChange,
  handleSizeChange, handleCurrentChange, searchList, handleExport, handleDelete, handleBatchDelete, getIndex } = useEventRecordPage({
  proxy,
  pageData,
  tableData,
  buildQuery: () => ({
    timeBegin: moment(formData.times[0]).valueOf(),
    timeEnd: moment(formData.times[1]).valueOf(),
    pageNum: pageData.pageNum,
    pageSize: pageData.pageSize,
    algorithmCodes: formData.algorithmCode ? [formData.algorithmCode] : [],
    categorys: ['10'],
    videoChannelName: formData.videoChannelName || undefined,
    reportStatus: formData.reportStatus === '' ? undefined : formData.reportStatus,
    propStr: formData.propStr,
    propColor: formData.propColor,
    propRelatedColor: formData.propRelatedColor,
    propType: formData.propType,
    propDirection: formData.propDirection
  }),
  onRemoved: closeRemoved
})

const vehicleValue = (row, key) => vehicleField(eventProperty(row.property), key, vehicleDictMap.value)

const handleImageClick = (row, type) => {
  if (!row[`${type}ImageError`]) {
    let imageUrl
    if (type === 'detected') {
      imageUrl = row.detectedPicture
    } else if (type === 'full') {
      imageUrl = row.fullPicture
    }
    // proxy.$imgView([imageUrl])
    console.log('预览图片:', imageUrl)
  }
}

const handleImgError = (e, row, type) => {
  row[`${type}ImageError`] = true
  e.target.src = new URL('@/assets/error-image.png', import.meta.url).href
}

onMounted(() => {
  getCarDict()
  const startDate = moment().startOf('day').format('YYYY-MM-DD HH:mm:ss')
  const endDate = moment().endOf('day').format('YYYY-MM-DD HH:mm:ss')
  formData.times = [startDate, endDate]
  init()
})
</script>

<style lang="scss" scoped>
@use '../event-console.scss';
.table-container {
  background-color: var(--theme-surface, #fff);
  padding: 0 15px;
  margin-top: 16px;

  .table-header {
    padding: 16px 0;
    overflow: hidden;

    .table-tools {
      float: right;
    }
  }
}

.operation-tools {
  .el-button {
    margin: 0;
    padding: 0 5px;
    font-weight: 500;
  }
}

.primary-text {
  color: var(--el-color-primary) !important;

  &:hover {
    color: var(--primary-dark) !important;
  }
}

.danger-text {
  color: var(--el-color-danger) !important;

  &:hover {
    color: var(--danger-color) !important;
  }
}
</style>
