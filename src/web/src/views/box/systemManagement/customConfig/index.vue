<template>
  <div class="custom-config ui-admin-page">
    <div class="page-header">
      <div class="title">{{ t('systemManage.customSettings') }}</div>
      <div class="actions">
        <el-button :disabled="busy" @click="handleReset" size="small">{{ t('action.reset') }}</el-button>
        <el-button type="primary" size="small" :disabled="busy || !logo" @click="handleSave">{{ t('action.save') }}</el-button>
      </div>
    </div>

    <el-form ref="formRef" :model="formData" :disabled="busy" :label-width="currentLocale === 'en-US' ? '160px' : '100px'">
      <el-form-item :label="t('systemManage.systemName')" prop="systemName" :rules="[
          { required: true, message: t('systemManage.enterSystemName'), trigger: 'blur'},
          { max: 32, message: t('systemManage.systemNameMaxLength'), trigger: 'blur' }
        ]">
        <el-input v-model.trim="formData.systemName" class="item-content" size="small" :placeholder="t('systemManage.enterSystemName')"></el-input>
      </el-form-item>

      <el-form-item :label="t('systemManage.uploadIcon')">
        <el-upload class="logo-uploader" action="#" :show-file-list="false" :auto-upload="false" :disabled="busy" :on-change="handleLogoChange" accept=".jpg,.jpeg,.bmp,.png">
          <img v-if="logo" :src="logo.url" class="logo">
          <i v-else class="el-icon-plus logo-uploader-icon"></i>
        </el-upload>
        <div class="upload-tip">
          <i class="el-icon-info"></i>
          {{ t('systemManage.uploadIconTip') }}
        </div>
      </el-form-item>
    </el-form>
  </div>
</template>

<script setup>
import { ref, reactive, onMounted, getCurrentInstance } from 'vue'
import defaultLogo from '@/assets/logo.png'
import { t, currentLocale } from '@/i18n'

const { proxy } = getCurrentInstance()

const formRef = ref(null)
const busy = ref(true)
const logo = ref(null)
const formData = reactive({ systemName: window.getGlobalConfig().platformName })

// 旧设备可能把 JPEG 保存在 .png 路径下，按图片内容确定提交格式。
async function prepareLogo(blob, checkSize = false) {
  const bytes = new Uint8Array(await blob.slice(0, 8).arrayBuffer())
  const png = [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a].every((b, i) => bytes[i] === b)
  const jpeg = bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff
  const bmp = bytes[0] === 0x42 && bytes[1] === 0x4d
  if (!png && !jpeg && !bmp) throw new Error(t('systemManage.uploadIconFormatError'))

  const mime = png ? 'image/png' : jpeg ? 'image/jpeg' : 'image/bmp'
  const url = await new Promise((resolve, reject) => {
    const reader = new FileReader()
    reader.onload = () => resolve(reader.result)
    reader.onerror = () => reject(new Error(t('systemManage.uploadIconLoadError')))
    reader.readAsDataURL(blob.slice(0, blob.size, mime))
  })
  const img = new Image()
  img.src = url
  try {
    await img.decode()
  } catch {
    throw new Error(t('systemManage.uploadIconLoadError'))
  }
  if (checkSize && (img.naturalWidth !== 100 || img.naturalHeight !== 100)) {
    throw new Error(t('systemManage.uploadIconSizeError'))
  }
  if (!bmp) return { url, fileType: jpeg ? '.jpg' : '.png' }

  const canvas = document.createElement('canvas')
  canvas.width = img.naturalWidth
  canvas.height = img.naturalHeight
  canvas.getContext('2d').drawImage(img, 0, 0)
  return { url: canvas.toDataURL('image/png'), fileType: '.png' }
}

async function loadLogo(url) {
  try {
    const response = await fetch(url, { cache: 'no-store' })
    if (response.ok) return await prepareLogo(await response.blob())
  } catch (error) {
    console.error('Load logo error:', error)
  }
  proxy.$message.error(t('systemManage.uploadIconLoadError'))
  return null
}

// 修改 favicon
const changeFavicon = (iconUrl) => {
  const timestamp = new Date().getTime()
  const cacheBustUrl = `${iconUrl}?v=${timestamp}`
  
  const link =
    document.querySelector("link[rel*='icon']") ||
    document.createElement('link')
  link.type = 'image/x-icon'
  link.rel = 'icon'
  link.href = cacheBustUrl

  if (!link.parentNode) {
    document.head.appendChild(link)
  }
  localStorage.setItem('logoUrl', iconUrl)
}

async function getLogo() {
  const { resData } = await proxy.$API.boxGetLogo({})
  if (resData?.systemName) {
    formData.systemName = resData.systemName
    window.getGlobalConfig().platformName = resData.systemName
    localStorage.setItem('platformName', resData.systemName)
    document.title = resData.systemName
    const logoTextElement = document.querySelector('.logo-text')
    if (logoTextElement) logoTextElement.textContent = resData.systemName
  }

  logo.value = await loadLogo(resData?.logoUrl || defaultLogo)
  if (logo.value && resData?.logoUrl) {
    changeFavicon(resData.logoUrl)
    const logoImgElement = document.querySelector('.logo-image')
    if (logoImgElement) logoImgElement.src = logo.value.url
  }
}

async function handleLogoChange(file) {
  busy.value = true
  try {
    logo.value = await prepareLogo(file.raw, true)
  } catch (error) {
    proxy.$message.error(error.message || t('systemManage.uploadIconLoadError'))
  } finally {
    busy.value = false
  }
}

async function saveLogo() {
  await proxy.$API.boxSetLogo({
    systemName: formData.systemName,
    logoFileType: logo.value.fileType,
    logoBase64: logo.value.url.split(',')[1]
  })
  proxy.$message.success(t('common.operationSucceeded'))
  await getLogo()
}

async function handleSave() {
  if (busy.value || !logo.value) return
  busy.value = true
  try {
    if (await formRef.value.validate().catch(() => false)) await saveLogo()
  } finally {
    busy.value = false
  }
}

async function handleReset() {
  if (busy.value) return
  busy.value = true
  try {
    const defaultImage = await loadLogo(defaultLogo)
    if (!defaultImage) return
    logo.value = defaultImage
    formData.systemName = t('system.defaultPlatformName')
    await saveLogo()
  } finally {
    busy.value = false
  }
}

onMounted(async () => {
  try {
    await getLogo()
  } catch (error) {
    console.error('Get logo error:', error)
  } finally {
    busy.value = false
  }
})
</script>

<style lang="scss" scoped>
.custom-config {
  padding: 0;
  background: transparent;

  > .el-form {
    box-sizing: border-box;
    max-width: 820px;
    padding: 24px;
    border: 1px solid var(--border-color);
    border-radius: 6px;
    background: var(--bg-white);
  }

  .page-header {
    display: flex;
    justify-content: space-between;
    align-items: center;
    gap: 16px;
    flex-wrap: wrap;
    margin-bottom: 18px;

    .title {
      font-size: 24px;
      line-height: 1.4;
      font-weight: 650;
      color: var(--text-primary);
    }

    .actions {
      .el-button + .el-button {
        margin-left: 12px;
      }
    }
  }

  .logo-uploader {
    padding-top: 8px;
    :deep(.el-upload) {
      border: 1px dashed var(--theme-border, #d9d9d9);
      border-radius: 6px;
      cursor: pointer;
      position: relative;
      overflow: hidden;

      &:hover {
        border-color: var(--primary-color);
      }
    }
  }

  .logo-uploader-icon {
    font-size: 28px;
    color: var(--theme-text-muted, #8c939d);
    width: 100px;
    height: 100px;
    line-height: 100px;
    text-align: center;
  }

  .logo {
    width: 100px;
    height: 100px;
    display: block;
  }

  .upload-tip {
    flex-basis: 100%;
    margin-top: 10px;
    color: var(--text-secondary);
    font-size: 12px;

    .el-icon-info {
      margin-right: 4px;
    }
  }
}

.item-content {
  width: 100%;
  max-width: 430px;
}
</style>
