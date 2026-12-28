<template>
  <div>
    <el-dialog :model-value="visible" :title="t('event.eventDetails')" width="800px" center @close="close" class="ui-admin-dialog ui-scroll-dialog event-detail-dialog">
      <div v-if="visible" class="content-body">
        <div class="info-item">
          <span class="info-item-title">{{ t('event.alarmType') }}{{ localeColon }}</span>
          <span class="info-item-content">{{ property.videoHealth ? t('videoHealth.title') : resolveResourceAlgorithmName(detailData) }}</span>
        </div>

        <!-- 所属通道 -->
        <div class="info-item">
          <span class="info-item-title">{{ t('event.channel') }}{{ localeColon }}</span>
          <span class="info-item-content">{{ detailData.channelName }}</span>
        </div>

        <template v-if="property.videoHealth">
          <div class="info-item">
            <span class="info-item-title">{{ t('videoHealth.reason') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ summaryText(detailData) }}</span>
          </div>
          <template v-if="property.videoHealth.lostTextureFraction != null">
            <div v-for="(label, key) in { detailRatio: 'detail', highFrequencyRatio: 'frequency', lostTextureFraction: 'lost' }" :key="key" class="info-item">
              <span class="info-item-title">{{ t('videoHealth.' + label) }}{{ localeColon }}</span>
              <span class="info-item-content">{{ ratio(property.videoHealth[key]) }}</span>
            </div>
          </template>
          <div class="info-item">
            <span class="info-item-title">{{ t('videoHealth.since') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ formatEventTime(property.videoHealth.startedAtMs) }}</span>
          </div>
        </template>
        <div v-else class="info-item">
          <span class="info-item-title">{{ t('event.areaName') }}{{ localeColon }}</span>
          <span class="info-item-content">{{ detailData.areaName }}</span>
        </div>

        <!-- 告警时间 -->
        <div class="info-item">
          <span class="info-item-title">{{ t('event.alarmTime') }}{{ localeColon }}</span>
          <span class="info-item-content">{{ formatEventTime(Number(detailData.timestamp)) }}</span>
        </div>

        <VlmResults class="event-vlm-results" :results="vlmResults" show-frame :event-id="detailData.id || detailData.messageId || ''" />

        <!-- 检测照 -->
        <div class="info-item" v-if="detailData.detectedPicture">
          <span class="info-item-title">{{ t('event.detectedImage') }}{{ localeColon }}</span>
          <el-image 
            class="capture-img3" 
            :src="detailData.detectedPicture" 
            fit="contain" 
            :preview-src-list="[detailData.detectedPicture]"
          >
            <template #error>
              <div class="image-slot">
                <ImageLoader 
                  width="176px" 
                  height="100px" 
                  :timestamp="Number(detailData.timestamp)" 
                />
              </div>
            </template>
          </el-image>
        </div>

        <!-- 工服底库照 -->
        <template v-if="hasFields(workClothesRecognitionData)">
          <div class="info-item">
            <span class="info-item-title">{{ t('event.baseImage') }}{{ localeColon }}</span>
            <el-image 
              class="capture-img3" 
              v-if="workClothesRecognitionData.baseImageUrl"
              :src="workClothesRecognitionData.baseImageUrl" 
              fit="contain" 
              :preview-src-list="[workClothesRecognitionData.baseImageUrl]"
            >
              <template #error>
                <div class="image-slot">
                  <ImageLoader 
                    width="176px" 
                    height="100px" 
                    :timestamp="Number(detailData.timestamp)" 
                  />
                </div>
              </template>
            </el-image>
            <span v-else class="image-missing">{{ t('common.noData') }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.workClothesLibrary') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ workClothesRecognitionData.groupName || t('common.noData') }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.similarity') }}{{ localeColon }}</span>
            <span class="info-item-content">
              {{ formatSimilarity(workClothesRecognitionData.matchDegree) || t('common.noData') }}
            </span>
          </div>
        </template>

        <!-- 机物 -->
        <template v-if="hasFields(machineMaterialData)">
          <div class="info-item">
            <span class="info-item-title">{{ t('event.baseImage') }}{{ localeColon }}</span>
            <el-image 
              class="capture-img3" 
              v-if="machineMaterialData.baseImageUrl"
              :src="machineMaterialData.baseImageUrl" 
              fit="contain" 
              :preview-src-list="[machineMaterialData.baseImageUrl]"
            >
              <template #error>
                <div class="image-slot">
                  <ImageLoader 
                    width="176px" 
                    height="100px" 
                    :timestamp="Number(detailData.timestamp)" 
                  />
                </div>
              </template>
            </el-image>
            <span v-else class="image-missing">{{ t('common.noData') }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.machineMaterialLibrary') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ machineMaterialData.groupName || t('common.noData') }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.similarity') }}{{ localeColon }}</span>
            <span class="info-item-content">
              {{ formatSimilarity(machineMaterialData.matchDegree) || t('common.noData') }}
            </span>
          </div>
        </template>

        <!-- 全景照 -->
        <div class="info-item-big" v-if="detailData.fullPicture">
          <span class="info-item-title">{{ t('event.fullImage') }}{{ localeColon }}</span>
          <el-image 
            class="capture-img3" 
            :src="detailData.fullPicture" 
            fit="contain" 
            :preview-src-list="[detailData.fullPicture]"
          >
            <template #error>
              <div class="image-slot">
                <ImageLoader 
                  width="176px" 
                  height="100px" 
                  :timestamp="Number(detailData.timestamp)" 
                />
              </div>
            </template>
          </el-image>
        </div>
      </div>

      <template #footer>
        <span class="dialog-footer">
          <el-button type="primary" @click="close" class="mv-el-button ui-secondary-button">{{ t('action.close') }}</el-button>
        </span>
      </template>
    </el-dialog>
  </div>
</template>

<script setup>
import { computed } from 'vue'
import { ratio, summaryText } from '../../videoAccess/diagnostics'
import { eventProperty, formatEventTime, hasFields } from '../eventDisplay'
import ImageLoader from '@/components/ImageLoader.vue'
import VlmResults from '@/components/VlmResults.vue'
import { t, localeColon } from '@/i18n'
import { resolveResourceAlgorithmName } from '@/utils/i18nResource'
import { formatSimilarity } from '@/utils/format'

const props = defineProps({
  visible: {
    type: Boolean,
    default: false
  },
  detailData: {
    type: Object,
    default: () => ({})
  }
})

const emit = defineEmits(['update:visible'])

const close = () => emit('update:visible', false)
const property = computed(() => eventProperty(props.detailData?.property))
const machineMaterialData = computed(() => property.value.machineMaterial || {})
const workClothesRecognitionData = computed(() => property.value.workClothesRecognition || {})
const vlmResults = computed(() => Array.isArray(property.value.vlmResults) ? property.value.vlmResults : [])
</script>

<style lang="scss" scoped>
@use '../../event-detail-dialog.scss' as detail;

.event-vlm-results { width: 100%; grid-column: 1 / -1; }
@include detail.layout;
</style>
