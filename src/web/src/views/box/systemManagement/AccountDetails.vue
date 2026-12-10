<template>
  <div class="ui-admin-page">
    <header class="ui-page-heading"><h1>{{ t('users.mine') }}</h1></header>
    <el-card v-if="profile">
      <el-descriptions :column="1" border>
        <el-descriptions-item :label="t('users.account')">{{ profile.account }}</el-descriptions-item>
        <el-descriptions-item :label="t('users.name')">{{ profile.name }}</el-descriptions-item>
        <el-descriptions-item :label="t('users.pages')">{{ admin ? t('users.full') : pageOptions.filter(p=>canVisit(p.index)).map(p=>t(p.titleKey)).join('、') || t('users.none') }}</el-descriptions-item>
        <el-descriptions-item :label="t('users.channels')">{{ admin ? t('common.all') : profile.channels.length }}</el-descriptions-item>
      </el-descriptions>
    </el-card>
  </div>
</template>
<script setup>
import { computed } from 'vue'
import { profile, canVisit, pageOptions } from '@/utils/accountAccess'
import { t } from '@/i18n'
const admin = computed(()=>profile.value?.account==='admin')
</script>
