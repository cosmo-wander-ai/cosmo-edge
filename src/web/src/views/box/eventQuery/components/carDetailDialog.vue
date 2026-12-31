<template>
  <div>
    <el-dialog :model-value="visible" :title="t('action.details')" width="800px" center @close="close" class="ui-admin-dialog ui-scroll-dialog event-detail-dialog">
      <div v-if="visible" class="content-body">
        <div class="info-item-big">
          <span class="info-item-title">{{ t('event.eventType') }}{{ localeColon }}</span>
          <span class="info-item-content">{{ resolveResourceAlgorithmName(detailData) }}</span>
        </div>

        <div class="info-item info-item-spacer"></div>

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

        <!-- 全景照 -->
        <div class="info-item" v-if="detailData.fullPicture">
          <span class="info-item-title">{{ t('event.fullImage') }}{{ localeColon }}</span>
          <el-image 
            class="capture-img4" 
            :src="detailData.fullPicture" 
            fit="contain" 
            :preview-src-list="[detailData.fullPicture]"
          >
            <template #error>
              <div class="image-slot">
                <ImageLoader 
                  width="280px" 
                  height="156px" 
                  :timestamp="Number(detailData.timestamp)" 
                />
              </div>
            </template>
          </el-image>
        </div>

        <!-- 车辆信息 -->
        <template v-if="hasFields(property.vehicle)">
          <div class="info-item">
            <span class="info-item-title">{{ t('event.vehiclePlateNumber') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ vehicleField(property, 'plate', vehicleDictMap) }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.vehicleType') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ vehicleField(property, 'vehicleClass', vehicleDictMap) }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.vehiclePlateColor') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ vehicleField(property, 'plateColor', vehicleDictMap) }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.vehicleBodyColor') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ vehicleField(property, 'vehicleColor', vehicleDictMap) }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.vehicleOrientation') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ vehicleField(property, 'orientation', vehicleDictMap) }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.enterTime') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ vehicleField(property, 'inAreaTime', vehicleDictMap) }}</span>
          </div>

          <div class="info-item">
            <span class="info-item-title">{{ t('event.leaveTime') }}{{ localeColon }}</span>
            <span class="info-item-content">{{ vehicleField(property, 'outAreaTime', vehicleDictMap) }}</span>
          </div>
        </template>

        <div class="info-item info-item-spacer"></div>

        <!-- 所属通道 -->
        <div class="info-item">
          <span class="info-item-title">{{ t('event.channel') }}{{ localeColon }}</span>
          <span class="info-item-content">{{ detailData.channelName }}</span>
        </div>

        <div class="info-item info-item-spacer"></div>

        <!-- 告警时间 -->
        <div class="info-item">
          <span class="info-item-title">{{ t('event.captureTime') }}{{ localeColon }}</span>
          <span class="info-item-content">{{ formatEventTime(Number(detailData.timestamp)) }}</span>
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
import { eventProperty, formatEventTime, hasFields, vehicleField } from '../eventDisplay'
import ImageLoader from '@/components/ImageLoader.vue'
import { t, localeColon } from '@/i18n'
import { resolveResourceAlgorithmName } from '@/utils/i18nResource'

const props = defineProps({
  visible: {
    type: Boolean,
    default: false
  },
  detailData: {
    type: Object,
    default: () => ({})
  },
  vehicleDictMap: {
    type: Object,
    default: () => ({})
  }
})

const emit = defineEmits(['update:visible'])

const close = () => emit('update:visible', false)
const property = computed(() => eventProperty(props.detailData?.property))
</script>

<style lang="scss" scoped>
@use '../../event-detail-dialog.scss' as detail;

@include detail.layout;
.info-item-spacer { display: none; }
</style>
