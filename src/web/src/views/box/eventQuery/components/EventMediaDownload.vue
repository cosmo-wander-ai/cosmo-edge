<template>
  <el-dropdown trigger="click" :disabled="unavailable" @command="download">
    <el-button :size="size" :disabled="unavailable" :loading="busy">
      {{ busy ? t('event.packingMedia', { done, total }) : t('event.batchDownload') }}
    </el-button>
    <template #dropdown>
      <el-dropdown-menu>
        <el-dropdown-item command="all">{{ t('event.downloadAllMedia') }}</el-dropdown-item>
        <el-dropdown-item command="images">{{ t('event.downloadImages') }}</el-dropdown-item>
        <el-dropdown-item command="videos">{{ t('event.downloadVideos') }}</el-dropdown-item>
      </el-dropdown-menu>
    </template>
  </el-dropdown>
</template>

<script setup>
import { computed, onBeforeUnmount, ref } from 'vue'
import { ElMessage } from 'element-plus'
import moment from 'moment'
import { t } from '@/i18n'
import { selectedMediaFiles, buildMediaArchive } from '../eventMediaArchive'

const props = defineProps({
  rows: { type: Array, required: true },
  selectedIds: { type: Array, required: true },
  disabled: Boolean,
  size: String
})
const busy = ref(false)
const done = ref(0)
const total = ref(0)
const unavailable = computed(() => props.disabled || busy.value || !props.selectedIds.length)
let controller
onBeforeUnmount(() => controller?.abort())

async function download(kind) {
  if (unavailable.value) return
  const files = selectedMediaFiles(props.rows, props.selectedIds, kind)
  if (!files.length) {
    ElMessage.info(t('event.noMediaToDownload'))
    return
  }
  busy.value = true
  total.value = files.length
  done.value = 0
  controller = new AbortController()
  try {
    const { archive, saved, failed } = await buildMediaArchive(files, controller.signal, count => { done.value = count })
    if (controller.signal.aborted) return
    if (!archive) {
      ElMessage.error(t('event.fileFetchFailed'))
      return
    }
    const link = document.createElement('a')
    const url = URL.createObjectURL(archive)
    try {
      link.href = url
      link.download = `events-${moment().format('YYYYMMDD-HHmmss')}.zip`
      document.body.appendChild(link)
      link.click()
    } finally {
      link.remove()
      setTimeout(() => URL.revokeObjectURL(url), 1000)
    }
    if (failed) ElMessage.warning(t('event.mediaDownloadPartial', { saved, failed }))
  } catch {
    if (!controller.signal.aborted) ElMessage.error(t('event.fileFetchFailed'))
  } finally {
    busy.value = false
    controller = undefined
  }
}
</script>
