<template>
  <div class="cosmo-live-prototype" :class="{ light: themeLight }">
    <div class="app" :class="{ four: screenType === 4, light: themeLight }">
      <div class="mast">
        <div class="mast-left">
          <span class="logo">◈</span>
          <span>AI BOX / 视频智能分析<br><small>INTELLIGENT VIDEO ANALYTICS</small></span>
        </div>
        <div class="mast-title">
          <strong>超瞳视频分析监控平台</strong>
          <small>CHAOTONG VIDEO ANALYSIS MONITORING PLATFORM</small>
        </div>
        <div class="mast-right">
          <b>● 实时接入中</b><br>
          COSMO · 数据直连
        </div>
      </div>

      <header class="top">
        <div class="brand">
          <div class="logo">◉</div>
          <div>
            <h1>实时展示</h1>
            <small>REAL-TIME MONITORING</small>
          </div>
          <span class="pill">实时数据</span>
          <nav class="nav" aria-label="功能导航">
            <button data-page="live" class="active">实时展示</button>
            <button data-page="image" @click="goPage('image')">图片分析</button>
            <button data-page="poll" @click="goPage('poll')">轮询展示</button>
            <button data-page="review" @click="goPage('review')">告警中心</button>
          </nav>
        </div>
        <div class="switch" id="modeSwitch">
          <button id="one" :class="{ active: screenType === 1 }" @click="switchScreen(1)">▣ 一屏</button>
          <button id="four" :class="{ active: screenType === 4 }" @click="switchScreen(4)">⊞ 四屏</button>
        </div>
        <div class="tools">
          <small><i class="dot" :class="{ off: !socketConnected }"></i><span>{{ socketConnected ? '实时连接' : '连接中' }}</span></small>
          <small class="clock">{{ currentTime }}</small>
          <button title="切换主题" @click="toggleTheme">{{ themeLight ? '☾' : '☀' }}</button>
          <button title="设置" @click="openSettings">⚙</button>
          <button title="页面全屏" @click="togglePageFullscreen">⛶</button>
          <button title="返回" @click="goBack">↩</button>
        </div>
      </header>

      <main class="workspace">
        <aside class="panel side">
          <div class="side-heading">
            <h2 class="section-title">通道列表</h2>
            <small>{{ onlineChannelCount }} / {{ camearList.length }} 在线</small>
          </div>
          <div class="search">
            <span>⌕</span>
            <input v-model="cameraFilterText" placeholder="搜索通道 / 设备" aria-label="搜索通道">
          </div>
          <div class="channels">
            <details v-for="group in channelGroups" :key="group.name" class="group" open>
              <summary>{{ group.name }} · {{ group.list.length }}</summary>
              <button
                v-for="camera in group.list"
                :key="camera.id"
                type="button"
                class="channel"
                :class="{ chosen: selectedChannelId === camera.id, offline: !isChannelOnline(camera) }"
                :title="`双击加载 ${camera.label}`"
                @click="selectChannel(camera)"
                @dblclick="loadChannel(camera)"
              >
                <span class="camicon">▣</span>
                <span class="ctext">
                  <b>通道 {{ String(camera.id).padStart(2, '0') }} · {{ camera.label }}</b>
                  <small><i class="dot" :class="{ off: !isChannelOnline(camera) }"></i>{{ channelStatus(camera).label }}</small>
                </span>
                <span class="count">{{ formatNumber(channelCount(camera)) }}</span>
              </button>
            </details>
            <small v-if="!filteredChannels.length">未找到匹配通道</small>
          </div>
          <div class="side-note">单击选择，双击加载至当前窗口。当前窗口：<span style="color:var(--cyan)">{{ String(currentSelectedIndex + 1).padStart(2, '0') }}</span></div>
          <div class="sidefoot">
            数据源：COSMO 实时接口<br>
            视频：FLV / WebRTC 实时流<br>
            告警：事件库 + WebSocket
          </div>
        </aside>

        <section class="wall" id="wall" aria-label="视频墙">
          <article
            v-for="(n, index) in screenType"
            :key="index"
            :ref="(el) => setWindowRef(el, index)"
            class="window"
            :class="{ selected: index === currentSelectedIndex }"
            @click="selectWindow(index)"
          >
            <div class="window-head">
              <b v-if="playedCameraList[index].id">通道 {{ String(playedCameraList[index].id).padStart(2, '0') }} · {{ playedCameraList[index].name }}</b>
              <b v-else>窗口 {{ index + 1 }} · 未加载</b>
              <span class="status" :class="{ off: windowStatus(index).off }">{{ windowStatus(index).text }}</span>
            </div>
            <div class="screen" :class="{ fill: windowFitModes[index] === 'cover' }">
              <flv
                v-if="playedCameraList[index].id"
                class="flv-host"
                chromeless
                v-model:fitMode="windowFitModes[index]"
                :channelId="String(playedCameraList[index].id)"
                :runAlgorithmId="playedCameraList[index].runAlgorithmId"
                :taskList="playedCameraList[index].taskList"
                :cameraName="playedCameraList[index].name"
                :index="index"
                :isFullScreen="null"
                @stop="clearWindow(index)"
              ></flv>
              <div v-else class="empty">
                <span>▣</span>
                <b>暂无视频</b>
                <p>双击左侧通道加载视频</p>
              </div>
              <span v-if="playedCameraList[index].id" class="stamp">{{ windowStamp(index) }}</span>
              <span v-if="playedCameraList[index].id" class="live" :class="{ local: windowIsLocal(index) }">{{ windowLiveLabel(index) }}</span>
              <span v-if="playedCameraList[index].id" class="watermark">{{ windowMeta(index) }}</span>
            </div>
            <div class="window-controls">
              <select
                class="algo-select"
                aria-label="算法叠加"
                :value="playedCameraList[index].runAlgorithmId"
                :disabled="!playedCameraList[index].id"
                @click.stop
                @change="changeOverlay(index, $event)"
              >
                <option value="">全部算法</option>
                <option
                  v-for="task in overlayTasks(index)"
                  :key="task.algorithmId"
                  :value="String(task.algorithmId)"
                >{{ resolveResourceAlgorithmName(task) }}</option>
              </select>
              <button type="button" title="诊断面板" :disabled="!playedCameraList[index].id" @click.stop="openDiagnose(index)">诊断</button>
              <span class="info">{{ playedCameraList[index].id ? 'RTSP · 25fps' : '' }}</span>
              <span class="spacer"></span>
              <button type="button" title="适应 / 填满" :disabled="!playedCameraList[index].id" @click.stop="toggleFit(index)">{{ windowFitModes[index] === 'cover' ? '适应' : '填满' }}</button>
              <button type="button" title="窗口全屏" :disabled="!playedCameraList[index].id" @click.stop="toggleWindowFullscreen(index)">⛶</button>
              <button type="button" title="关闭窗口" :disabled="!playedCameraList[index].id" @click.stop="clearWindow(index)">×</button>
            </div>
          </article>
        </section>

        <aside class="stats" id="stats">
          <div class="metrics" id="metrics">
            <div
              v-for="card in metricCards"
              :key="card.label"
              class="panel metric"
              :class="{ filtered: filterKey === card.kpiKey }"
              @click="applyKpiFilter(card.kpiKey)"
            >
              <span class="metric-icon" :style="{ background: card.color }">
                <svg v-if="card.icon === 'warn'" viewBox="0 0 24 24" aria-hidden="true">
                  <path d="M12 3.2 20.9 19.4H3.1z" fill="none" stroke="#fff" stroke-width="1.7" stroke-linejoin="round" />
                  <path d="M12 8.9v4.8" stroke="#fff" stroke-width="1.8" stroke-linecap="round" />
                  <circle cx="12" cy="16.7" r="1" fill="#fff" />
                </svg>
                <span v-else>{{ card.glyph }}</span>
              </span>
              <div>
                <label>{{ card.label }}</label>
                <strong :style="{ color: card.color }">{{ formatNumber(card.value) }}</strong><em>条</em>
              </div>
            </div>
          </div>

          <section class="panel chart">
            <div class="chart-head">
              <h2 class="section-title">近 7 日告警趋势</h2>
              <small>{{ statsRange }}</small>
            </div>
            <div class="legend">
              <span><i style="background:#f53f3f"></i>告警总量</span>
              <span><i style="background:#daa81c"></i>高置信 ≥ 0.8</span>
            </div>
            <div class="chart-body" @mouseleave="hideTip">
              <svg viewBox="0 0 340 100" preserveAspectRatio="none">
                <defs>
                  <linearGradient id="trendfill" x1="0" y1="0" x2="0" y2="1">
                    <stop stop-color="#f53f3f" stop-opacity=".22" />
                    <stop offset="1" stop-color="#f53f3f" stop-opacity=".012" />
                  </linearGradient>
                </defs>
                <line v-for="tick in trendTicks" :key="'t' + tick.value" x1="29" x2="330" :y1="tick.y" :y2="tick.y" stroke="var(--line)" stroke-dasharray="3 4" />
                <text v-for="tick in trendTicks" :key="'l' + tick.value" x="23" :y="tick.y + 3" text-anchor="end">{{ tick.label }}</text>
                <polygon :points="trendArea" fill="url(#trendfill)" />
                <polyline :points="trendLine" fill="none" stroke="#f53f3f" stroke-width="2" vector-effect="non-scaling-stroke" />
                <polyline :points="trendHighLine" fill="none" stroke="#daa81c" stroke-dasharray="4 4" stroke-width="1.6" vector-effect="non-scaling-stroke" />
                <g v-for="dot in trendDots" :key="dot.label">
                  <circle :cx="dot.x" :cy="dot.y" r="2.6" fill="#f53f3f" />
                  <circle :cx="dot.x" :cy="dot.hy" r="2" fill="#daa81c" />
                  <text :x="dot.x" y="96" text-anchor="middle">{{ dot.label }}</text>
                  <rect :x="dot.x - 19" y="0" width="38" height="82" fill="transparent" @mousemove="showTrendTip($event, dot)" @mouseleave="hideTip" />
                </g>
              </svg>
            </div>
          </section>

          <section class="panel chart">
            <div class="chart-head">
              <h2 class="section-title">24 小时告警分布</h2>
              <small>今日 · 小时</small>
            </div>
            <div class="legend">
              <span><i style="background:#A2A2A2"></i>低 &lt; 0.6</span>
              <span><i style="background:#4D8CCB"></i>中 0.6–0.8</span>
              <span><i style="background:#E4301F"></i>高 ≥ 0.8</span>
            </div>
            <div class="chart-body" @mouseleave="hideTip">
              <svg viewBox="0 0 340 88" preserveAspectRatio="none">
                <line v-for="tick in hourTicks" :key="'h' + tick.value" x1="23" x2="334" :y1="tick.y" :y2="tick.y" stroke="var(--line)" stroke-dasharray="3 4" />
                <text v-for="tick in hourTicks" :key="'hl' + tick.value" x="18" :y="tick.y + 3" text-anchor="end">{{ tick.label }}</text>
                <rect
                  v-for="bar in hourBars"
                  :key="bar.hour"
                  :x="bar.x"
                  :y="bar.y"
                  width="8.7"
                  :height="bar.height"
                  rx="1"
                  :fill="bar.color"
                  @mousemove="showHourTip($event, bar)"
                  @mouseleave="hideTip"
                  @click="toggleFilter('hour', bar.hour)"
                />
                <text v-for="label in hourLabels" :key="'x' + label.hour" :x="label.x" y="84" text-anchor="middle">{{ label.label }}</text>
              </svg>
            </div>
          </section>

          <section class="panel chart">
            <div class="chart-head">
              <h2 class="section-title">视频通道告警排名</h2>
              <small>近 7 日 · 点击筛选</small>
            </div>
            <div class="rank">
              <button
                v-for="row in rankRows"
                :key="row.name"
                type="button"
                class="rankrow"
                :class="{ filtered: filterKey === 'channel' && filterValue === row.name }"
                :title="`筛选通道 ${row.name}`"
                @click="toggleFilter('channel', row.name)"
              >
                <span>通道 {{ row.code }} · {{ row.short }}</span>
                <span class="track"><i :style="{ background: row.color, width: row.width }"></i></span>
                <b>{{ formatNumber(row.count) }}</b>
              </button>
              <small v-if="!rankRows.length">暂无通道统计</small>
            </div>
          </section>

          <section class="panel chart">
            <div class="chart-head">
              <h2 class="section-title">告警类型占比</h2>
              <small>近 7 日 · 点击筛选</small>
            </div>
            <div class="types">
              <div class="donut" @mouseleave="hideTip">
                <svg viewBox="0 0 100 100">
                  <circle cx="50" cy="50" r="37" fill="none" stroke="var(--line)" stroke-width="15" />
                  <circle
                    v-for="slice in typeSlices"
                    :key="slice.name"
                    cx="50"
                    cy="50"
                    r="37"
                    fill="none"
                    :stroke="slice.color"
                    stroke-width="15"
                    pathLength="100"
                    :stroke-dasharray="slice.dash"
                    :stroke-dashoffset="slice.offset"
                    transform="rotate(-90 50 50)"
                    style="cursor:pointer"
                    @mousemove="showTypeTip($event, slice)"
                    @click="toggleFilter('kind', slice.name)"
                  />
                </svg>
                <div class="center"><strong>{{ formatNumber(typeTotal) }}</strong><small>告警总量</small></div>
              </div>
              <div class="typelegend">
                <button
                  v-for="(item, index) in typeStats"
                  :key="item.name"
                  type="button"
                  class="typekey"
                  :class="{ filtered: filterKey === 'kind' && filterValue === item.name }"
                  @click="toggleFilter('kind', item.name)"
                >
                  <span><i :style="{ background: typeColors[index] }"></i>{{ item.name }}</span>
                  <b>{{ formatNumber(item.count) }} · {{ typePercent(item.count) }}%</b>
                </button>
              </div>
            </div>
          </section>
        </aside>
      </main>

      <section class="panel events" aria-label="实时事件记录">
        <div class="eventhead">
          <div class="left">
            <h2 class="section-title">实时事件记录</h2>
            <small>{{ eventCountLabel }}</small>
            <span v-if="filterLabel" class="pill">{{ filterLabel }}</span>
            <button v-if="filterLabel" type="button" @click="clearFilter">清除筛选 ×</button>
          </div>
          <div class="right">
            <small><i class="dot" :class="{ off: !socketConnected }"></i>{{ autoRefresh ? '自动刷新中' : '实时连接' }}</small>
            <button type="button" @click="manualRefresh">＋ 刷新事件</button>
            <button type="button" :class="{ active: autoRefresh }" @click="toggleAutoRefresh">{{ autoRefresh ? 'Ⅱ 暂停刷新' : '▶ 自动刷新' }}</button>
            <button type="button" title="向左滚动" @click="scrollEvents(-1)">‹</button>
            <button type="button" title="向右滚动" @click="scrollEvents(1)">›</button>
          </div>
        </div>
        <div ref="eventListRef" class="eventlist">
          <button v-for="event in filteredEvents" :key="eventKey(event)" type="button" class="event" @click="openEventDetail(event)">
            <div class="thumb">
              <div class="thumb-fallback">▣</div>
              <img v-if="eventThumb(event)" :src="eventThumb(event)" :alt="eventKind(event)" style="position:absolute;inset:0;z-index:1" @error="$event.target.remove()">
              <span class="event-tag">{{ eventKind(event) }}</span>
              <span class="confidence" :style="{ color: confidenceColor(event) }">{{ confidenceText(event) }}</span>
            </div>
            <div class="event-info">
              <span>{{ event.channelName || '未命名通道' }} · {{ eventStatus(event) }}</span>
              <small>{{ eventClock(event) }}</small>
            </div>
          </button>
          <div v-if="!filteredEvents.length" class="noevents">{{ filterLabel ? '当前筛选下没有事件，点击清除筛选查看全部。' : '今日暂无告警事件。' }}</div>
        </div>
      </section>
    </div>

    <div v-if="toastVisible" class="toast">{{ toastText }}</div>
    <div v-if="tooltip.visible" class="tooltip" :style="{ left: tooltip.x + 'px', top: tooltip.y + 'px' }">{{ tooltip.text }}</div>

    <div v-if="activeModal" class="overlay" @click.self="closeModal">
      <div class="modal" :class="{ clip: activeModal === 'clip' }" role="dialog" aria-modal="true">
        <div class="modal-head">
          <h2>{{ modalTitle }}</h2>
          <button type="button" aria-label="关闭" @click="closeModal">×</button>
        </div>

        <template v-if="activeModal === 'detail'">
          <div class="detail-img">
            <div class="empty"><span>▣</span><b>暂无抓拍图</b></div>
            <img v-if="modalThumb" :src="modalThumb" alt="事件抓拍" style="position:relative;z-index:1" @error="$event.target.remove()">
          </div>
          <div class="kv">
            <div v-for="row in modalDetailRows" :key="row[0]"><small>{{ row[0] }}</small>{{ row[1] }}</div>
          </div>
          <small>{{ modalEvent && modalEvent.video ? '证据片段已留存，点击“查看原始视频”播放。' : '该事件尚未留存视频片段，仅展示抓拍图。' }}</small>
          <div class="modal-actions">
            <button type="button" @click="openReview(modalEvent)">通用复核</button>
            <button type="button" class="active" @click="openClip(modalEvent)">▶ 查看原始视频</button>
            <button type="button" @click="closeModal">关闭</button>
          </div>
        </template>

        <template v-else-if="activeModal === 'review'">
          <div class="stampbar">
            <span><b>告警时间</b> {{ eventTime(reviewTarget) }}</span>
            <span><b>复核时间</b> {{ reviewStamp }} <small>（点确认即记录）</small></span>
          </div>
          <div class="detail-img">
            <div class="empty"><span>▣</span><b>暂无抓拍图</b></div>
            <img v-if="reviewThumb" :src="reviewThumb" alt="事件抓拍" style="position:relative;z-index:1" @error="$event.target.remove()">
          </div>
          <p>{{ eventKey(reviewTarget) }} · {{ reviewTarget?.channelName || '—' }} · {{ eventKind(reviewTarget) }}</p>
          <div class="review-options">
            <label><input v-model="reviewResult" type="radio" value="正确告警"> 正确告警</label>
            <label><input v-model="reviewResult" type="radio" value="误检"> 误检</label>
          </div>
          <div v-if="reviewResult === '误检'">
            <label for="reviewReason">误检原因（必填）</label>
            <textarea id="reviewReason" v-model="reviewReason" placeholder="请输入误检原因"></textarea>
          </div>
          <div class="error" role="alert">{{ reviewError }}</div>
          <div class="modal-actions">
            <button type="button" @click="closeModal">取消</button>
            <button type="button" class="active" @click="submitReview">确认</button>
          </div>
          <small>当前版本只在本机记录复核结果；提交后端接口待接入。</small>
        </template>

        <template v-else-if="activeModal === 'clip'">
          <div class="stampbar">
            <span><b>事件</b> {{ eventKey(clipEvent) }}</span>
            <span><b>通道</b> {{ clipEvent?.channelName || '—' }}</span>
            <span><b>告警时间</b> {{ eventTime(clipEvent) }}</span>
            <span class="tag-red"><b>片段</b> {{ clipFrom }} → {{ clipTo }}</span>
          </div>
          <div v-if="clipVideo" class="clip-stage">
            <video :src="clipVideo" controls autoplay playsinline></video>
          </div>
          <div v-else class="clip-stage">
            <span class="clip-tag">● 证据片段 · 未留存</span>
            <div class="empty" style="position:absolute;inset:0;display:grid;place-items:center">
              <span>▣</span><b>该事件没有视频片段</b>
            </div>
          </div>
          <div class="clip-meta">
            <div><small>片段时长</small>{{ clipVideo ? '事件留存片段' : '未留存' }}</div>
            <div><small>存储</small>{{ clipVideo ? '本地事件存储' : '—' }}</div>
            <div><small>告警时间</small>{{ eventTime(clipEvent) }}</div>
            <div><small>通道</small>{{ clipEvent?.channelName || '—' }}</div>
          </div>
          <small>{{ clipVideo ? '播放的是事件库中留存的原始视频。' : '当前事件库中没有该事件的 MP4；需要告警前后各 5 秒片段时，要在视频接入侧开启片段留存。' }}</small>
          <div class="modal-actions">
            <button type="button" :disabled="!clipVideo" @click="downloadClip">下载片段</button>
            <button type="button" @click="viewLive">查看实时画面</button>
            <button type="button" class="active" @click="closeModal">关闭</button>
          </div>
        </template>

        <template v-else-if="activeModal === 'reviewResult'">
          <p style="color:var(--green)">✓ 复核已记录</p>
          <div class="stampbar">
            <span><b>复核时间</b> {{ reviewRecord.reviewTime }}</span>
            <span><b>告警时间</b> {{ reviewRecord.alarmTime }}</span>
          </div>
          <div class="kv">
            <div><small>事件编号</small>{{ reviewRecord.eventId }}</div>
            <div><small>通道</small>{{ reviewRecord.channel }}</div>
            <div><small>复核结果</small>{{ reviewRecord.result }}</div>
            <div><small>误检原因</small>{{ reviewRecord.reason || '—' }}</div>
            <div><small>记录位置</small>本机浏览器</div>
            <div><small>后端提交</small>待接口接入</div>
          </div>
          <small>复核时间已记录；当前版本未调用后端复核提交接口。</small>
          <div class="modal-actions">
            <button type="button" class="active" @click="closeModal">完成</button>
          </div>
        </template>

        <template v-else-if="activeModal === 'diagnose'">
          <LiveDiagnosticsPanel
            v-if="diagnoseCamera"
            :channel-id="diagnoseCamera.id"
            :algorithm-id="diagnoseCamera.algorithmId"
            @close="closeModal"
          />
        </template>

        <template v-else-if="activeModal === 'settings'">
          <div class="setting-row">
            <span>主题模式</span>
            <select v-model="themeLight">
              <option :value="false">深蓝科技风</option>
              <option :value="true">浅色模式</option>
            </select>
          </div>
          <div class="setting-row">
            <span>自动刷新（每 30 秒）</span>
            <button type="button" :class="{ active: autoRefresh }" @click="toggleAutoRefresh">{{ autoRefresh ? '开启' : '关闭' }}</button>
          </div>
          <div class="setting-row">
            <span>数据源</span>
            <small>COSMO 实时接口 · 事件库 / WebSocket</small>
          </div>
          <div class="setting-row">
            <span>当前窗口</span>
            <small>窗口 {{ currentSelectedIndex + 1 }} · {{ playedCameraList[currentSelectedIndex].name || '未加载' }}</small>
          </div>
          <div class="modal-actions">
            <button type="button" @click="goCustomConfig">进入后台配置</button>
            <button type="button" @click="manualRefresh">刷新数据</button>
            <button type="button" class="active" @click="closeModal">完成</button>
          </div>
        </template>
      </div>
    </div>
  </div>
</template>

<script setup>
import { computed, getCurrentInstance, onBeforeUnmount, onMounted, reactive, ref } from 'vue'
import moment from 'moment'
import flv from '../components/flvVideo.vue'
import LiveDiagnosticsPanel from '../components/LiveDiagnosticsPanel.vue'
import { resolveResourceAlgorithmName } from '@/utils/i18nResource'

const { proxy } = getCurrentInstance()
const $API = proxy.$API
const router = proxy.$router

const CHANNEL_COLORS = ['#A97038', '#66A7C1', '#DDD22E', '#D778B9']
const typeColors = ['#F87A72', '#13C487', '#C5C75F', '#FF7F07']
const TYPE_NAMES = ['未戴安全帽', '未穿反光衣', '人员闯入', '其他']

const currentTime = ref('')
const screenType = ref(1)
const windowFitModes = ref(['contain', 'contain', 'contain', 'contain'])
const windowRefs = ref([])
const camearList = ref([])
const cameraFilterText = ref('')
const selectedChannelId = ref(null)
const currentSelectedIndex = ref(0)
const playedCameraList = ref([
  { id: '', name: '', taskList: [], runAlgorithmId: '' },
  { id: '', name: '', taskList: [], runAlgorithmId: '' },
  { id: '', name: '', taskList: [], runAlgorithmId: '' },
  { id: '', name: '', taskList: [], runAlgorithmId: '' }
])

const eventList = ref([])
const todayEventList = ref([])
const weekEventList = ref([])
const eventListRef = ref(null)
const alarmCount = ref(0)
const weekTrend = ref(Array(7).fill(0))
const weekHigh = ref(Array(7).fill(0))
const weekLabels = ref(Array.from({ length: 7 }, (_, index) => moment().subtract(6 - index, 'day').format('MM/DD')))
const todayHigh = ref(0)
const pendingTotal = ref(0)
const hourBuckets = ref(Array.from({ length: 24 }, (_, hour) => ({ hour, count: 0, avg: 0 })))
const channelRank = ref([])
const channelWeekCounts = ref({})
const typeStats = ref(TYPE_NAMES.map((name) => ({ name, count: 0 })))

const filterKey = ref(null)
const filterValue = ref(null)
const tooltip = reactive({ visible: false, text: '', x: 0, y: 0 })
const toastVisible = ref(false)
const toastText = ref('')
let toastTimer = null
const socketConnected = ref(false)
const autoRefresh = ref(false)
const themeLight = ref(false)

const activeModal = ref(null)
const modalEvent = ref(null)
const clipEvent = ref(null)
const reviewTarget = ref(null)
const reviewResult = ref('')
const reviewReason = ref('')
const reviewError = ref('')
const reviewStamp = ref('')
const reviewRecord = ref({})
const reviewThumb = computed(() => eventThumb(reviewTarget.value))
const diagnoseCamera = ref(null)

let socket = null
let socketTimer = null
let reconnectTimer = null
let timeInterval = null
let autoRefreshTimer = null
let dashboardRefreshTimer = null
let isDestroyed = false

const weekTotal = computed(() => weekTrend.value.reduce((sum, value) => sum + Number(value || 0), 0))
const statsRange = computed(() => `${weekLabels.value[0] || ''} – ${weekLabels.value[6] || ''}`)
const onlineChannelCount = computed(() => camearList.value.filter(isChannelOnline).length)
const filteredChannels = computed(() => {
  const q = cameraFilterText.value.trim().toLowerCase()
  if (!q) return camearList.value
  return camearList.value.filter((camera) => `${camera.id} ${camera.label} ${camera.group || ''} ${camera.place || ''}`.toLowerCase().includes(q))
})
const channelGroups = computed(() => {
  const groups = new Map()
  filteredChannels.value.forEach((camera) => {
    const name = camera.group || '视频通道'
    if (!groups.has(name)) groups.set(name, [])
    groups.get(name).push(camera)
  })
  return Array.from(groups, ([name, list]) => ({ name, list }))
})

const metricCards = computed(() => [
  { kpiKey: 'today', label: '今日告警', value: alarmCount.value, color: '#ab2428', icon: 'warn' },
  { kpiKey: 'week', label: '近 7 日累计', value: weekTotal.value, color: '#3A86E0', glyph: '▤' },
  { kpiKey: 'high', label: '今日高置信', value: todayHigh.value, color: '#daa81c', glyph: '◈' },
  { kpiKey: 'pending', label: '待处理事件', value: pendingTotal.value, color: '#27A86F', glyph: '△' }
])

const trendMax = computed(() => Math.max(700, Math.ceil(Math.max(0, ...weekTrend.value) / 100) * 100))
const trendX = (index) => 30 + index * 49.3
const trendY = (value) => 79 - (Number(value || 0) / trendMax.value) * (79 - 6)
const trendTicks = computed(() => [0, trendMax.value / 3, trendMax.value * 2 / 3, trendMax.value].map((value) => ({
  value,
  label: Math.round(value),
  y: trendY(value)
})))
const trendDots = computed(() => weekTrend.value.map((value, index) => ({
  value,
  high: weekHigh.value[index] || 0,
  x: trendX(index),
  y: trendY(value),
  hy: trendY(weekHigh.value[index] || 0),
  label: weekLabels.value[index] || '',
  fullLabel: weekLabels.value[index] ? `${weekLabels.value[index].split('/')[0]}月${weekLabels.value[index].split('/')[1]}日` : ''
})))
const trendLine = computed(() => trendDots.value.map((dot) => `${dot.x},${dot.y}`).join(' '))
const trendHighLine = computed(() => trendDots.value.map((dot) => `${dot.x},${dot.hy}`).join(' '))
const trendArea = computed(() => `${trendX(0)},79 ${trendLine.value} ${trendX(6)},79`)

const hourMax = computed(() => Math.max(40, Math.ceil(Math.max(1, ...hourBuckets.value.map((item) => item.count)) / 10) * 10))
const hourBars = computed(() => hourBuckets.value.map((item) => {
  const height = (Number(item.count || 0) / hourMax.value) * 60
  return {
    ...item,
    height,
    y: 68 - height,
    x: 26 + item.hour * 12.8,
    color: item.avg >= 0.8 ? '#E4301F' : item.avg >= 0.6 ? '#4D8CCB' : '#A2A2A2'
  }
}))
const hourTicks = computed(() => [0, hourMax.value / 2, hourMax.value].map((value) => ({
  value,
  label: Math.round(value),
  y: 68 - (value / hourMax.value) * 60
})))
const hourLabels = computed(() => [0, 4, 8, 12, 16, 20, 23].map((hour) => ({
  hour,
  label: `${String(hour).padStart(2, '0')}:00`,
  x: 30 + hour * 12.8
})))

const typeTotal = computed(() => typeStats.value.reduce((sum, item) => sum + Number(item.count || 0), 0))
const typeSlices = computed(() => {
  let offset = 0
  return typeStats.value.map((item, index) => {
    const percent = typeTotal.value ? (Number(item.count || 0) / typeTotal.value) * 100 : 0
    const dash = Math.max(0, percent - 0.7)
    const slice = {
      name: item.name,
      count: item.count,
      color: typeColors[index],
      dash: `${dash} ${100 - dash}`,
      offset: `${-offset}`
    }
    offset += percent
    return slice
  })
})

const rankRows = computed(() => {
  const counts = channelWeekCounts.value
  const source = camearList.value.length
    ? camearList.value.map((camera) => ({
      name: camera.label,
      code: String(camera.id).padStart(2, '0'),
      count: Number(counts[camera.label] || 0)
    }))
    : channelRank.value.map((row) => ({ name: row.name, code: String(row.id || '').padStart(2, '0'), count: row.count }))
  const max = Math.max(1, ...source.map((row) => row.count))
  return source
    .slice()
    .sort((a, b) => b.count - a.count)
    .slice(0, 6)
    .map((row, index) => ({
      ...row,
      short: row.name.length > 4 ? row.name.slice(0, 4) : row.name,
      width: `${(row.count / max) * 100}%`,
      color: CHANNEL_COLORS[index % CHANNEL_COLORS.length]
    }))
})

const filterLabel = computed(() => {
  if (!filterKey.value) return ''
  if (filterKey.value === 'today') return '今日告警'
  if (filterKey.value === 'week') return '近 7 日累计'
  if (filterKey.value === 'high') return '今日高置信'
  if (filterKey.value === 'pending') return '待处理事件'
  if (filterKey.value === 'channel') return `通道 · ${filterValue.value}`
  if (filterKey.value === 'kind') return String(filterValue.value)
  return `${String(filterValue.value).padStart(2, '0')}:00`
})
const filteredEvents = computed(() => {
  if (!filterKey.value) return eventList.value
  if (filterKey.value === 'today') {
    return todayEventList.value.length ? todayEventList.value : eventList.value
  }
  if (filterKey.value === 'week') {
    return weekEventList.value.slice(0, 120)
  }
  const list = todayEventList.value.length ? todayEventList.value : eventList.value
  if (filterKey.value === 'high') {
    return list.filter((event) => confidenceOf(event) >= 0.8)
  }
  if (filterKey.value === 'pending') {
    return list.filter((event) => eventStatus(event) === '待处理')
  }
  if (filterKey.value === 'channel') {
    return list.filter((event) => event.channelName === filterValue.value)
  }
  if (filterKey.value === 'kind') {
    return list.filter((event) => eventKind(event) === filterValue.value)
  }
  return list.filter((event) => moment(Number(event.timestamp)).hour() === filterValue.value)
})
const eventCountLabel = computed(() => `${filteredEvents.value.length} 条${filterKey.value ? ' / 已筛选' : ''}`)

const modalTitle = computed(() => {
  if (activeModal.value === 'detail') return '告警事件详情'
  if (activeModal.value === 'clip') return '告警视频回看 · 前后各 5 秒'
  if (activeModal.value === 'diagnose') return '通道诊断'
  if (activeModal.value === 'settings') return '设置'
  if (activeModal.value === 'review') return '通用复核'
  if (activeModal.value === 'reviewResult') return '复核确认结果'
  return ''
})
const modalThumb = computed(() => eventThumb(modalEvent.value))
const modalDetailRows = computed(() => {
  const event = modalEvent.value || {}
  return [
    ['事件编号', eventKey(event)],
    ['告警类型', eventKind(event)],
    ['视频通道', event.channelName || '—'],
    ['发生时间', eventTime(event)],
    ['置信度', confidenceText(event)],
    ['处理状态', eventStatus(event)],
    ['证据片段', event.video ? '已留存' : '未留存']
  ]
})
const clipVideo = computed(() => {
  const raw = clipEvent.value?.video || ''
  if (!raw) return ''
  return raw.startsWith('http') || raw.startsWith('/') ? raw : `/${raw}`
})
const clipFrom = computed(() => clipBoundary(-5))
const clipTo = computed(() => clipBoundary(5))

function clipBoundary(offsetSeconds) {
  const base = Number(clipEvent.value?.timestamp)
  if (!Number.isFinite(base) || base <= 0) return '—'
  return moment(base).add(offsetSeconds, 'seconds').format('HH:mm:ss')
}

function formatNumber(value) {
  return Number(value || 0).toLocaleString('en-US')
}

function typePercent(value) {
  return typeTotal.value ? ((Number(value || 0) / typeTotal.value) * 100).toFixed(1) : '0.0'
}

function channelStatus(channel) {
  if (!channel) return { label: '离线', tone: 'offline', online: false }
  if (Number(channel.channelType) === 3) return { label: '离线视频', tone: 'local', online: false }
  if (Number(channel.status) === 1) return { label: '实时 · RTSP', tone: 'online', online: true }
  if (Number(channel.status) === 2) return { label: '校验异常', tone: 'warning', online: false }
  if (Number(channel.status) === 3) return { label: '分辨率不支持', tone: 'warning', online: false }
  return { label: '离线', tone: 'offline', online: false }
}

function isChannelOnline(channel) {
  return Boolean(channel) && Number(channel.channelType) !== 3 && Number(channel.status) === 1
}

function canPlay(channel) {
  return Boolean(channel) && (Number(channel.status) === 1 || Number(channel.channelType) === 3)
}

function channelCount(channel) {
  return Number(channelWeekCounts.value[channel.label] || 0)
}

function findChannel(id) {
  return camearList.value.find((camera) => String(camera.id) === String(id))
}

function windowStatus(index) {
  const camera = playedCameraList.value[index]
  if (!camera?.id) return { text: '未连接', off: true }
  const channel = findChannel(camera.id)
  const status = channelStatus(channel)
  const count = channel ? channelCount(channel) : 0
  return {
    text: status.online ? `● ${status.label}${count ? `　告警 ${formatNumber(count)}` : ''}` : `● ${status.label}`,
    off: !status.online
  }
}

function windowChannel(index) {
  return findChannel(playedCameraList.value[index]?.id)
}

function windowStamp(index) {
  const camera = playedCameraList.value[index]
  if (!camera?.id) return ''
  return `CAM-${String(camera.id).padStart(2, '0')} · ${camera.name}`
}

function windowIsLocal(index) {
  const channel = windowChannel(index)
  return !channel || Number(channel.channelType) === 3 || !isChannelOnline(channel)
}

function windowLiveLabel(index) {
  const channel = windowChannel(index)
  if (!channel) return '● LIVE / 实时'
  if (Number(channel.channelType) === 3) return '● 离线视频 / 本地'
  return isChannelOnline(channel) ? '● LIVE / 实时' : `● ${channelStatus(channel).label}`
}

function windowMeta(index) {
  const channel = windowChannel(index)
  if (!channel) return ''
  if (Number(channel.channelType) === 3) return '本地视频'
  return isChannelOnline(channel) ? 'RTSP · 实时流' : '—'
}

function selectWindow(index) {
  currentSelectedIndex.value = index
}

function selectChannel(camera) {
  selectedChannelId.value = camera.id
}

function switchScreen(type) {
  screenType.value = type
  if (type === 1 && currentSelectedIndex.value > 0) currentSelectedIndex.value = 0
  localStorage.setItem('screenStatus', JSON.stringify({ screenType: type, currentSelectedIndex: currentSelectedIndex.value }))
}

function changeOverlay(index, event) {
  playedCameraList.value[index] = {
    ...playedCameraList.value[index],
    runAlgorithmId: event.target.value || ''
  }
}

function overlayTasks(index) {
  const tasks = playedCameraList.value[index]?.taskList || []
  return tasks.filter((task) => task.enableStatus == 1 || task.enableStatus === undefined)
}

function toggleFit(index) {
  windowFitModes.value[index] = windowFitModes.value[index] === 'cover' ? 'contain' : 'cover'
}

function clearWindow(index) {
  playedCameraList.value[index] = { id: '', name: '', taskList: [], runAlgorithmId: '' }
  if (currentSelectedIndex.value === index) selectedChannelId.value = null
}

function getDefaultOverlayAlgorithmId(taskList) {
  const enabled = Array.isArray(taskList)
    ? taskList.filter((task) => task.enableStatus == 1 || task.enableStatus === undefined)
    : []
  return enabled.length === 1 ? String(enabled[0].algorithmId || '') : ''
}

function loadChannel(camera) {
  if (!canPlay(camera)) {
    showToast(`${camera?.label || '该通道'}当前离线，无法打开视频`)
    return
  }
  const index = currentSelectedIndex.value
  playedCameraList.value[index] = {
    id: camera.id,
    name: camera.label,
    taskList: Array.isArray(camera.taskList) ? camera.taskList : [],
    runAlgorithmId: getDefaultOverlayAlgorithmId(camera.taskList)
  }
  selectedChannelId.value = camera.id
  if (screenType.value === 4) {
    if (index >= 3) {
      const emptyIndex = playedCameraList.value.findIndex((item) => item.id === '')
      if (emptyIndex !== -1) currentSelectedIndex.value = emptyIndex
    } else {
      currentSelectedIndex.value += 1
    }
  }
}

function toggleTheme() {
  themeLight.value = !themeLight.value
}

function goPage(page) {
  if (page === 'image') {
    router.push('/imageAnalysis')
  } else if (page === 'review') {
    router.push('/eventQuery/alarmRecord')
  } else if (page === 'access') {
    router.push('/videoAccess')
  } else if (page === 'poll') {
    showToast('轮询展示页尚未开发，本版先完成实时展示页')
  }
}

function goBack() {
  router.back()
}

async function togglePageFullscreen() {
  try {
    if (document.fullscreenElement) {
      await document.exitFullscreen()
    } else {
      await document.documentElement.requestFullscreen()
    }
  } catch {
    showToast('浏览器不允许全屏，请使用浏览器全屏功能')
  }
}

async function toggleWindowFullscreen(index) {
  const element = windowRefs.value[index]
  if (!element) return
  try {
    if (document.fullscreenElement) {
      await document.exitFullscreen()
    } else if (element.requestFullscreen) {
      await element.requestFullscreen()
    } else {
      showToast('当前浏览器不支持窗口全屏')
    }
  } catch {
    showToast('当前浏览器不允许全屏')
  }
}

function setWindowRef(element, index) {
  if (element) windowRefs.value[index] = element
}

function updateTime() {
  currentTime.value = moment().format('YYYY-MM-DD HH:mm:ss')
}

function showToast(text) {
  toastText.value = text
  toastVisible.value = true
  clearTimeout(toastTimer)
  toastTimer = setTimeout(() => { toastVisible.value = false }, 2400)
}

function hideTip() {
  tooltip.visible = false
}

function showTip(event, text) {
  tooltip.text = text
  tooltip.visible = true
  tooltip.x = Math.max(8, Math.min(event.clientX + 12, window.innerWidth - 230))
  tooltip.y = Math.max(8, Math.min(event.clientY + 12, window.innerHeight - 110))
}

function showTrendTip(event, dot) {
  showTip(event, `${dot.fullLabel}\n告警总量：${formatNumber(dot.value)} 条\n高置信：${formatNumber(dot.high)} 条`)
}

function showHourTip(event, bar) {
  showTip(event, `${String(bar.hour).padStart(2, '0')}:00–${String(bar.hour).padStart(2, '0')}:59\n告警：${formatNumber(bar.count)} 条\n平均置信度：${Number(bar.avg || 0).toFixed(2)}`)
}

function showTypeTip(event, slice) {
  showTip(event, `${slice.name}\n${formatNumber(slice.count)} 条 · ${typePercent(slice.count)}%`)
}

function toggleFilter(key, value) {
  if (filterKey.value === key && filterValue.value === value) {
    clearFilter()
    return
  }
  filterKey.value = key
  filterValue.value = value
  hideTip()
}

function clearFilter() {
  filterKey.value = null
  filterValue.value = null
}

function applyKpiFilter(key) {
  if (!key) return
  if (filterKey.value === key) {
    clearFilter()
    return
  }
  filterKey.value = key
  filterValue.value = null
  hideTip()
}

function scrollEvents(direction) {
  eventListRef.value?.scrollBy({ left: direction * 420, behavior: 'smooth' })
}

function normalizeEvent(event) {
  if (!event) return event
  if (typeof event.property === 'string') {
    try {
      event.property = JSON.parse(event.property)
    } catch {
      event.property = {}
    }
  }
  return event
}

function normalizeEventRows(rows = []) {
  return rows.map((row) => normalizeEvent(row))
}

function eventKey(event) {
  return event?.id || event?.messageId || event?.recordId || `${event?.timestamp || ''}-${event?.channelName || ''}`
}

function eventTime(event) {
  if (!event) return '—'
  const timestamp = Number(event.timestamp)
  if (Number.isFinite(timestamp) && timestamp > 0) return moment(timestamp).format('YYYY-MM-DD HH:mm:ss')
  return event.alarmTime || event.time || '—'
}

function eventClock(event) {
  const full = eventTime(event)
  return full.length >= 19 ? full.slice(11) : full
}

function eventThumb(event) {
  return event?.detectedPicture || event?.fullPicture || ''
}

function eventStatus(event) {
  return Number(event?.reportStatus) === 1 || Number(event?.handleStatus) === 1 ? '已处理' : '待处理'
}

function eventKind(event) {
  const name = event?.algorithmName || event?.algorithmCode || ''
  if (/安全帽|helmet/i.test(name)) return '未戴安全帽'
  if (/反光衣|工作服|workwear|vest/i.test(name)) return '未穿反光衣'
  if (/闯入|入侵|intrusion|area/i.test(name)) return '人员闯入'
  return '其他'
}

function confidenceOf(event) {
  const property = event?.property || {}
  const raw = property.confidence ??
    property.target?.confidence ??
    property.targets?.[0]?.confidence ??
    property.recognition?.matchDegree
  const value = Number(raw)
  if (!Number.isFinite(value) || value < 0) return -1
  return value > 1 ? value / 100 : value
}

function confidenceText(event) {
  const value = confidenceOf(event)
  return value < 0 ? '—' : value.toFixed(2)
}

function confidenceColor(event) {
  const value = confidenceOf(event)
  if (value < 0) return 'var(--muted)'
  if (value >= 0.8) return 'var(--green)'
  if (value >= 0.6) return 'var(--amber)'
  return '#a494f5'
}

function openEventDetail(event) {
  modalEvent.value = event
  activeModal.value = 'detail'
}

function openReview(event) {
  if (!event) return
  reviewTarget.value = event
  reviewResult.value = ''
  reviewReason.value = ''
  reviewError.value = ''
  reviewStamp.value = moment().format('YYYY-MM-DD HH:mm:ss')
  activeModal.value = 'review'
}

function submitReview() {
  if (!reviewResult.value) {
    reviewError.value = '请选择正确告警或误检'
    return
  }
  const reason = reviewResult.value === '误检' ? reviewReason.value.trim() : ''
  if (reviewResult.value === '误检' && !reason) {
    reviewError.value = '请输入误检原因'
    return
  }
  const reviewTime = moment().format('YYYY-MM-DD HH:mm:ss')
  reviewRecord.value = {
    reviewTime,
    alarmTime: eventTime(reviewTarget.value),
    eventId: eventKey(reviewTarget.value),
    channel: reviewTarget.value?.channelName || '—',
    result: reviewResult.value,
    reason
  }
  try {
    const key = 'cosmo-live-review-records'
    const rows = JSON.parse(localStorage.getItem(key) || '[]')
    rows.unshift(reviewRecord.value)
    localStorage.setItem(key, JSON.stringify(rows.slice(0, 500)))
  } catch (error) {
    // 本机记录失败不影响本次复核展示
  }
  activeModal.value = 'reviewResult'
}

function openClip(event) {
  if (!event) return
  clipEvent.value = event
  activeModal.value = 'clip'
}

function openDiagnose(index) {
  const camera = playedCameraList.value[index]
  if (!camera?.id) return
  diagnoseCamera.value = { id: String(camera.id), algorithmId: camera.runAlgorithmId || '' }
  activeModal.value = 'diagnose'
}

function openSettings() {
  activeModal.value = 'settings'
}
function goCustomConfig() {
  closeModal()
  router.push('/systemManagement/customConfig')
}


function closeModal() {
  activeModal.value = null
  modalEvent.value = null
  clipEvent.value = null
  diagnoseCamera.value = null
  reviewTarget.value = null
  reviewResult.value = ''
  reviewReason.value = ''
  reviewError.value = ''
  reviewStamp.value = ''
  reviewRecord.value = {}
}

function goEventCenter() {
  const event = modalEvent.value
  closeModal()
  router.push({ path: '/eventQuery/alarmRecord', query: event ? { eventId: String(eventKey(event)) } : {} })
}

function viewLive() {
  const event = clipEvent.value
  const camera = camearList.value.find((item) => String(item.id) === String(event?.videoChannelId) || item.label === event?.channelName)
  closeModal()
  if (camera) loadChannel(camera)
}

function downloadClip() {
  if (!clipVideo.value) return
  window.open(clipVideo.value, '_blank')
}

function queryWarnRecord() {
  const params = {
    timeBegin: moment().startOf('day').valueOf(),
    timeEnd: moment().endOf('day').valueOf(),
    algorithmCodes: [],
    categorys: [],
    pageNum: 1,
    pageSize: 30
  }
  $API.boxQueryEvent(params).then((res) => {
    eventList.value = normalizeEventRows(res?.resData?.rows || [])
    alarmCount.value = Number(res?.resData?.total || 0)
  }).catch(() => {
    eventList.value = []
    alarmCount.value = 0
  })
}

function dayQuery(day, pageSize) {
  return $API.boxQueryEvent({
    timeBegin: day.startOf('day').valueOf(),
    timeEnd: day.endOf('day').valueOf(),
    algorithmCodes: [],
    categorys: [],
    pageNum: 1,
    pageSize
  }).then((res) => ({
    day,
    rows: normalizeEventRows(res?.resData?.rows || []),
    total: Number(res?.resData?.total || 0)
  })).catch(() => ({ day, rows: [], total: 0 }))
}

async function queryDashboard() {
  const days = Array.from({ length: 7 }, (_, index) => moment().subtract(6 - index, 'day'))
  const today = moment()
  const [weekResults, todayResult, pendingResult] = await Promise.all([
    Promise.all(days.map((day) => dayQuery(day, 120))),
    dayQuery(today, 300),
    $API.boxQueryEvent({
      timeBegin: today.startOf('day').valueOf(),
      timeEnd: today.endOf('day').valueOf(),
      algorithmCodes: [],
      categorys: [],
      pageNum: 1,
      pageSize: 1,
      reportStatus: 0
    }).then((res) => Number(res?.resData?.total || 0)).catch(() => 0)
  ])

  weekLabels.value = days.map((day) => day.format('MM/DD'))
  weekTrend.value = weekResults.map((item) => item.total)
  weekHigh.value = weekResults.map((item) => {
    if (!item.total || !item.rows.length) return 0
    const high = item.rows.filter((row) => confidenceOf(row) >= 0.8).length
    return Math.round(item.total * high / item.rows.length)
  })

  const weekRows = weekResults.flatMap((item) => item.rows)
  weekEventList.value = weekRows
  const weekScale = weekRows.length ? weekTotal.value / weekRows.length : 0
  const weekGroups = weekRows.reduce((groups, row) => {
    const name = row.channelName || '未命名通道'
    groups[name] = (groups[name] || 0) + 1
    return groups
  }, {})
  channelWeekCounts.value = Object.fromEntries(
    Object.entries(weekGroups).map(([name, count]) => [name, Math.round(count * weekScale)])
  )
  channelRank.value = Object.entries(weekGroups)
    .map(([name, count], index) => ({ id: index + 1, name, count: Math.round(count * weekScale) }))
    .sort((a, b) => b.count - a.count)
    .slice(0, 6)

  const todayRows = todayResult.rows
  todayEventList.value = todayRows
  const todayScale = todayRows.length ? todayResult.total / todayRows.length : 0
  todayHigh.value = todayRows.length
    ? Math.round(todayResult.total * todayRows.filter((row) => confidenceOf(row) >= 0.8).length / todayRows.length)
    : 0
  pendingTotal.value = pendingResult

  hourBuckets.value = Array.from({ length: 24 }, (_, hour) => {
    const rows = todayRows.filter((row) => moment(Number(row.timestamp)).hour() === hour)
    const scored = rows.map(confidenceOf).filter((value) => value >= 0)
    const avg = scored.length ? scored.reduce((sum, value) => sum + value, 0) / scored.length : 0
    return { hour, count: Math.round(rows.length * todayScale), avg }
  })

  const weekTypes = weekRows.reduce((groups, row) => {
    const name = eventKind(row)
    groups[name] = (groups[name] || 0) + 1
    return groups
  }, {})
  typeStats.value = TYPE_NAMES.map((name) => ({
    name,
    count: Math.round((weekTypes[name] || 0) * weekScale)
  }))
}

function refreshDashboard() {
  queryWarnRecord()
  queryDashboard()
}

function manualRefresh() {
  refreshDashboard()
  showToast('已刷新事件与统计')
}

function toggleAutoRefresh() {
  autoRefresh.value = !autoRefresh.value
  if (autoRefreshTimer) {
    clearInterval(autoRefreshTimer)
    autoRefreshTimer = null
  }
  if (autoRefresh.value) {
    autoRefreshTimer = setInterval(refreshDashboard, 30000)
  }
}

function scheduleDashboardRefresh() {
  if (dashboardRefreshTimer) clearTimeout(dashboardRefreshTimer)
  dashboardRefreshTimer = setTimeout(() => {
    queryDashboard()
  }, 1200)
}

function initsocketUrl() {
  try {
    socket = new WebSocket($API.bigScreenWs())
  } catch {
    return
  }
  socket.onopen = () => {
    socketConnected.value = true
    socketTimer = setInterval(() => {
      if (socket?.readyState === WebSocket.OPEN) {
        socket.send(JSON.stringify({ token: localStorage.getItem('token') }))
      }
    }, 60000)
  }
  socket.onerror = () => { socketConnected.value = false }
  socket.onmessage = (message) => {
    try {
      const event = normalizeEvent(JSON.parse(message.data))
      eventList.value.unshift(event)
      if (eventList.value.length > 30) eventList.value.pop()
      alarmCount.value += 1
      showToast(`收到新告警：${eventKind(event)} · ${event.channelName || event.videoChannelId || ''}`)
      scheduleDashboardRefresh()
    } catch {
      // Ignore malformed socket payloads.
    }
  }
  socket.onclose = () => {
    socketConnected.value = false
    if (socketTimer) {
      clearInterval(socketTimer)
      socketTimer = null
    }
    if (isDestroyed) return
    reconnectTimer = setTimeout(initsocketUrl, 30000)
  }
}

function initCameraList() {
  try {
    const saved = JSON.parse(localStorage.getItem('screenStatus') || 'null')
    if (saved && [1, 4].includes(Number(saved.screenType))) {
      screenType.value = Number(saved.screenType)
      currentSelectedIndex.value = Math.max(0, Math.min(3, Number(saved.currentSelectedIndex || 0)))
    }
  } catch {
    screenType.value = 1
  }

  $API.getChannelList({ pageNum: 1, pageSize: 1000 }).then((res) => {
    const rows = res?.resData?.rows || []
    camearList.value = rows.map((item) => ({
      id: item.videoChannelId,
      label: item.channelName,
      status: item.channelStatus,
      channelType: item.channelType,
      taskList: Array.isArray(item.taskList) ? item.taskList : [],
      group: item.deviceName || item.groupName || 'AI 分析设备',
      place: item.installLocation || item.channelName
    }))
    initPlayedCamera(camearList.value)
  }).catch(() => {
    camearList.value = []
    showToast('通道列表加载失败')
  })
}

function initPlayedCamera(childCameras) {
  try {
    const saved = JSON.parse(localStorage.getItem('playedCameraList') || 'null')
    if (Array.isArray(saved)) {
      saved.slice(0, 4).forEach((item, index) => {
        const camera = childCameras.find((row) => String(row.id) === String(item?.id))
        if (!camera) return
        const taskList = Array.isArray(camera.taskList) ? camera.taskList : []
        const algorithm = taskList.find((task) => String(task.algorithmId) === String(item?.runAlgorithmId || ''))
        playedCameraList.value[index] = {
          id: camera.id,
          name: camera.label,
          taskList,
          runAlgorithmId: algorithm ? String(item.runAlgorithmId) : ''
        }
      })
    }
  } catch {
    // Ignore broken local layout state.
  }

  const routeQuery = proxy.$route?.query || {}
  const queryValue = (value) => Array.isArray(value) ? value[0] : value
  const requestedChannelId = queryValue(routeQuery.channelId)
  const requestedAlgorithmId = queryValue(routeQuery.algorithmId)
  const requestedCamera = childCameras.find((camera) => String(camera.id) === String(requestedChannelId || ''))
  if (requestedCamera) {
    const taskList = Array.isArray(requestedCamera.taskList) ? requestedCamera.taskList : []
    const requestedTask = taskList.find((task) => task.enableStatus == 1 && String(task.algorithmId) === String(requestedAlgorithmId || ''))
    playedCameraList.value[0] = {
      id: requestedCamera.id,
      name: requestedCamera.label,
      taskList,
      runAlgorithmId: requestedTask ? String(requestedAlgorithmId) : ''
    }
    currentSelectedIndex.value = 0
  }

  if (!playedCameraList.value.some((camera) => camera.id)) {
    const first = childCameras.find(canPlay) || childCameras[0]
    if (first) {
      playedCameraList.value[0] = {
        id: first.id,
        name: first.label,
        taskList: Array.isArray(first.taskList) ? first.taskList : [],
        runAlgorithmId: getDefaultOverlayAlgorithmId(first.taskList)
      }
    }
  }
}

function handleKeydown(event) {
  if (event.key === 'Escape' && activeModal.value) closeModal()
}

onMounted(() => {
  updateTime()
  timeInterval = setInterval(updateTime, 1000)
  initCameraList()
  queryWarnRecord()
  queryDashboard()
  initsocketUrl()
  window.addEventListener('keydown', handleKeydown)
})

onBeforeUnmount(() => {
  isDestroyed = true
  if (timeInterval) clearInterval(timeInterval)
  if (socketTimer) clearInterval(socketTimer)
  if (reconnectTimer) clearTimeout(reconnectTimer)
  if (autoRefreshTimer) clearInterval(autoRefreshTimer)
  if (dashboardRefreshTimer) clearTimeout(dashboardRefreshTimer)
  if (socket) socket.close()
  window.removeEventListener('keydown', handleKeydown)
})
</script>

<style lang="scss" src="./live-prototype.scss"></style>
