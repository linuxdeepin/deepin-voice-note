// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

// Tiptap 运行时入口脚本。
// 结构分层：
//   - 编辑器初始化模块（createTiptapEditor）：建立并长期保留
//   - 通道绑定模块（bindTiptapChannel）：正式 QWebChannel 接口
//   - 工具栏模块（createFormatToolbar）：富文本格式 + 资源插入区
//   - 图片交互模块（setupImagePaste）：粘贴落盘往返 / 远程阻止

import { Editor } from '@tiptap/core'

import { createTiptapExtensions } from './tiptap-extensions.js'
import { createEmptyDoc } from '../schema/document-envelope.js'
import { bindTiptapChannel, setVoiceBridge } from './tiptap-channel.js'
import { createFormatToolbar } from './format-toolbar.js'
import { setupImagePaste, setupImageViewAndMenu } from './image-interactions.js'
import { shouldFocusEditorOnDocumentMouseDown } from './focus-behavior.js'
import { setTiptapSearchQuery, clearTiptapSearch } from './search-extension.js'
import { currentTranscriptCopyText, currentTranscriptMenuCopyText, copyTranscriptTextViaBridge, installTranscriptCopyHandler } from './transcript-copy.js'
import { installEmptyPlaceholderState } from './empty-placeholder-state.js'
import { installClipboardCopyNormalizer } from './clipboard-copy.js'
import { installVoicePlaybackSpaceShortcut } from './voice-playback-shortcut.js'
import { createResourceInsertionSelection } from './resource-insertion-selection.js'
import { isGeneratedNoteTitle, normalizeNoteTitle, noteTitlePresentation, sanitizeNoteTitleInput } from './note-title.js'
import { DEFAULT_TIPTAP_UI_STRINGS, normalizeTiptapUiStrings } from './ui-strings.js'

const uiStrings = { ...DEFAULT_TIPTAP_UI_STRINGS }

// ---------------------------------------------------------------------------
// 编辑器初始化模块（本接口不替换此模块）
// ---------------------------------------------------------------------------

function createTiptapEditor(element) {
  const editor = new Editor({
    element,
    extensions: createTiptapExtensions(uiStrings),
    content: createEmptyDoc(),
  })
  // CSS pseudo-element reads attr() from ProseMirror itself, not #app.
  editor.view.dom.dataset.emptyPlaceholder = uiStrings.bodyPlaceholder
  return editor
}


function contentScrollElement() {
  return document.getElementById('content-scroll') || document.scrollingElement || document.documentElement
}

function setupTransientScrollbar() {
  let scrollHideTimer = 0
  const scrollTarget = contentScrollElement()
  const showScrollbar = () => {
    scrollTarget.classList.add('dvn-scrolling')
    if (scrollHideTimer) window.clearTimeout(scrollHideTimer)
    scrollHideTimer = window.setTimeout(() => {
      scrollTarget.classList.remove('dvn-scrolling')
      scrollHideTimer = 0
    }, 1500)
  }
  scrollTarget.addEventListener('scroll', showScrollbar, { passive: true })
}


// ---------------------------------------------------------------------------
// 正文缩放：工具栏是应用 chrome，必须固定，不参与富文本缩放。
// QtWebEngine 的整页 zoom 会把工具栏一起放大；Tiptap 侧改为只缩放
// 标题和正文内容区，工具栏/分割线仍保持 48px/30px 设计体系。
// ---------------------------------------------------------------------------

const CONTENT_ZOOM_MIN = 0.5
const CONTENT_ZOOM_MAX = 3
const CONTENT_ZOOM_STEP = 1.1
let editorContentZoom = 1

function clampEditorContentZoom(value) {
  const zoom = Number(value)
  if (!Number.isFinite(zoom) || zoom <= 0) return editorContentZoom
  return Math.max(CONTENT_ZOOM_MIN, Math.min(CONTENT_ZOOM_MAX, zoom))
}

function applyEditorContentZoom(value) {
  editorContentZoom = clampEditorContentZoom(value)
  const normalized = Math.round(editorContentZoom * 1000) / 1000
  document.documentElement.style.setProperty('--dvn-editor-content-zoom', String(normalized))
  for (const element of [document.getElementById('note-title-host'), appElement]) {
    if (!element) continue
    // CSS zoom already reduces the element's logical layout width. Compensating
    // with 100 / zoom shrinks it a second time, leaving only one character per
    // line at high magnification. Keep its natural width to match Summernote's
    // native WebEngine zoom: content is anchored at the left and wraps normally.
    element.style.zoom = String(normalized)
    element.style.width = ''
  }
  document.documentElement.dataset.dvnEditorContentZoom = String(normalized)
  window.dispatchEvent(new CustomEvent('dvn-tiptap-content-zoom-changed', { detail: { zoom: normalized } }))
  return normalized
}

function multiplyEditorContentZoom(factor) {
  const multiplier = Number(factor)
  if (!Number.isFinite(multiplier) || multiplier <= 0) return editorContentZoom
  return applyEditorContentZoom(editorContentZoom * multiplier)
}

function installEditorContentZoomShortcuts() {
  window.addEventListener('keydown', (event) => {
    if (!(event.ctrlKey || event.metaKey) || event.altKey) return
    const key = event.key
    if (key !== '+' && key !== '=' && key !== '-' && key !== '_' && key !== '0') return

    event.preventDefault()
    event.stopPropagation()
    if (key === '0') {
      applyEditorContentZoom(1)
    } else if (key === '-' || key === '_') {
      multiplyEditorContentZoom(1 / CONTENT_ZOOM_STEP)
    } else {
      multiplyEditorContentZoom(CONTENT_ZOOM_STEP)
    }
  }, true)
}

function installEditorContentZoomWheel() {
  window.addEventListener('wheel', (event) => {
    if (!(event.ctrlKey || event.metaKey) || event.altKey) return

    // Ctrl+滚轮在 QtWebEngine 默认会触发整页 zoom，导致工具栏、分割线和
    // 下拉框一起缩放/闪动。这里直接截断浏览器默认行为，只把缩放应用到
    // note-title-host 与正文 appElement，保证 toolbar-host 始终是固定 chrome。
    event.preventDefault()
    event.stopPropagation()
    if (event.deltaY === 0) return
    multiplyEditorContentZoom(event.deltaY < 0 ? CONTENT_ZOOM_STEP : 1 / CONTENT_ZOOM_STEP)
  }, { capture: true, passive: false })
}

// ---------------------------------------------------------------------------
// 启动
// ---------------------------------------------------------------------------

setupTransientScrollbar()
installTranscriptCopyHandler()
installEditorContentZoomWheel()
const appElement = document.getElementById('app')
const editor = createTiptapEditor(appElement)

installVoicePlaybackSpaceShortcut(editor)
const resourceInsertionSelection = createResourceInsertionSelection(editor)
installEmptyPlaceholderState(editor, appElement)
let tiptapBridge = null
// TTP-023：复制/剪切统一走纯文本 + 去掉 data-pm-slice 的 HTML，避免粘贴时另起一段；
// 光标所在块为空时通过宿主清空剪贴板，避免复制到上一次的残留内容。
installClipboardCopyNormalizer(editor, {
  clearClipboard: () => {
    if (tiptapBridge?.jsClearClipboard) {
      tiptapBridge.jsClearClipboard()
    }
  },
})
if (typeof window !== 'undefined') {
  window.__dvnTiptapEditor = editor
  window.__dvnTiptapContextTranscript = null
  window.__dvnTiptapContextPointer = null
  window.__dvnTiptapGetContextTranscriptCopyText = function () {
    return currentTranscriptCopyText({ useContext: true, allowCachedContext: true, allowWholeContext: true, allowCachedRecent: true })
  }
  window.__dvnTiptapGetContextTranscriptMenuCopyText = function () {
    return currentTranscriptMenuCopyText()
  }
  window.__dvnTiptapGetShortcutTranscriptCopyText = function () {
    return currentTranscriptCopyText({ useContext: false, allowCachedRecent: true })
  }
  window.__dvnTiptapCopyContextTranscript = function () {
    return copyTranscriptTextViaBridge(tiptapBridge)
  }
  window.__dvnTiptapSelectContextAll = function () {
    const transcript = window.__dvnTiptapContextTranscript
    if (transcript && document.contains(transcript)) {
      const range = document.createRange()
      range.selectNodeContents(transcript)
      const selection = window.getSelection()
      selection.removeAllRanges()
      selection.addRange(range)
      return true
    }
    return editor.chain().focus().selectAll().run()
  }
  window.__dvnTiptapSelectVoiceBlockFromElement = function (element) {
    const voiceBox = element && element.closest ? element.closest('.voiceBox') : null
    if (!voiceBox || !document.contains(voiceBox)) return false
    const pos = editor.view.posAtDOM(voiceBox, 0)
    if (pos == null || pos < 0) return false
    return editor.chain().focus().setNodeSelection(pos).run()
  }
  window.__dvnTiptapSelectImageFromElement = function (element) {
    const img = element && element.closest ? element.closest('img[data-rel-path]') : null
    if (!img || !document.contains(img)) return false
    const nodeDom = img.closest('[data-dvn-image-node]') || img
    const pos = editor.view.posAtDOM(nodeDom, 0)
    if (pos == null || pos < 0) return false
    return editor.chain().focus().setNodeSelection(pos).run()
  }
  window.__dvnTiptapUndo = function () {
    return editor.chain().focus().undo().run()
  }
  window.__dvnTiptapRedo = function () {
    return editor.chain().focus().redo().run()
  }
  window.__dvnTiptapSetSearchQuery = function (query) {
    return setTiptapSearchQuery(editor, query)
  }
  window.__dvnTiptapClearSearch = function () {
    return clearTiptapSearch(editor)
  }
  window.__dvnTiptapCaptureInsertionPointFromClient = function (left, top) {
    return resourceInsertionSelection.captureAtClientPoint(left, top)
  }
  window.__dvnTiptapClearInsertionSelection = function () {
    resourceInsertionSelection.clear()
    return true
  }
  window.__dvnTiptapSetContentZoom = function (zoom) {
    return applyEditorContentZoom(zoom)
  }
  window.__dvnTiptapApplyNativeZoomFactor = function (factor) {
    return multiplyEditorContentZoom(factor)
  }
  window.__dvnTiptapGetContentZoom = function () {
    return editorContentZoom
  }
}
installEditorContentZoomShortcuts()
applyEditorContentZoom(1)
const toolbarHost = document.getElementById('toolbar-host')
const titleInput = document.getElementById('note-title-input')
let pendingPickImage = false
let pendingRecordVoice = false
let currentTitleNoteId = -1
let savedTitle = ''
let titleSyncing = false
let toolbar = null
const resourceButtonsEnabled = { voice: true, image: true, playback: true }

function mountToolbar() {
  toolbar?.destroy()
  toolbarHost.replaceChildren()
  toolbar = createFormatToolbar(editor, toolbarHost, uiStrings)
  toolbar.setNoteId(currentTitleNoteId)
  toolbar.setResourceButtonsEnabled(resourceButtonsEnabled.voice, resourceButtonsEnabled.image)

  // 工具栏可能先于 QWebChannel 完成绑定就已经可见。先缓存用户操作，
  // 避免首次点击在 bridge 尚未就绪时被静默丢弃。
  toolbar.setOnPickImage(() => {
    resourceInsertionSelection.capture()
    if (tiptapBridge?.jsRequestPickImage) {
      tiptapBridge.jsRequestPickImage()
    } else {
      pendingPickImage = true
    }
  })
  toolbar.setOnRecordVoice(() => {
    if (tiptapBridge?.jsRequestRecordVoice) {
      tiptapBridge.jsRequestRecordVoice()
    } else {
      pendingRecordVoice = true
    }
  })
  return toolbar
}

mountToolbar()

function updateTitleLayout() {
  if (!titleInput) return
  titleInput.style.height = 'auto'
  const titleInputHeight = Math.max(34, titleInput.scrollHeight || 0)
  titleInput.style.height = `${titleInputHeight}px`

  // 不能直接读取 note-title-host.scrollHeight：它受 --dvn-title-host-height
  // 旧值的 min-height 影响，窗口变宽后会导致标题区无法回缩。这里按
  // 固定上下内边距 13px + 4px 与文本高度计算真实标题区高度。
  const titleHeight = Math.max(68, Math.ceil(titleInputHeight + 17))
  document.documentElement.style.setProperty('--dvn-title-host-height', `${titleHeight}px`)
}

function syncNoteTitleStyle(value) {
  titleInput.classList.toggle('is-custom', Boolean(value) && !isGeneratedNoteTitle(value, uiStrings.generatedTitlePrefix))
}

function setNoteTitle(value) {
  const presentation = noteTitlePresentation(value, uiStrings.generatedTitlePrefix)
  titleSyncing = true
  // 系统生成的默认标题只作为占位提示，不写进 textarea 的真实 value。
  // 这样新建笔记后直接输入就是新标题，不需要先全选删除“未命名文本N”。
  titleInput.value = presentation.value
  titleInput.placeholder = presentation.placeholder
  titleInput.classList.toggle('is-custom', presentation.isCustom)
  updateTitleLayout()
  titleSyncing = false
}

function loadNoteTitle(noteId, title) {
  currentTitleNoteId = Number(noteId)
  toolbar?.setNoteId(currentTitleNoteId)
  savedTitle = normalizeNoteTitle(title)
  setNoteTitle(savedTitle)
}

function commitNoteTitle() {
  if (titleSyncing || currentTitleNoteId <= 0) return
  const normalized = normalizeNoteTitle(titleInput.value)
  if (!normalized || normalized === savedTitle) {
    setNoteTitle(savedTitle)
    return
  }
  tiptapBridge?.renameCurrentNote?.(normalized)
  savedTitle = normalized
  setNoteTitle(savedTitle)
}

titleInput.addEventListener('input', () => {
  const sanitized = sanitizeNoteTitleInput(titleInput.value)
  if (titleInput.value !== sanitized) titleInput.value = sanitized
  syncNoteTitleStyle(titleInput.value.trim())
  updateTitleLayout()
})
titleInput.addEventListener('blur', commitNoteTitle)
titleInput.addEventListener('keydown', (event) => {
  if (event.key === 'Enter') {
    event.preventDefault()
    commitNoteTitle()
    titleInput.blur()
  }
})
window.addEventListener('resize', updateTitleLayout)
window.addEventListener('dvn-tiptap-content-zoom-changed', updateTitleLayout)
updateTitleLayout()

if (typeof window !== 'undefined') {
  window.__dvnTiptapSetResourceButtonsEnabled = function (voiceEnabled, imageEnabled, playbackEnabled = true) {
    resourceButtonsEnabled.voice = Boolean(voiceEnabled)
    resourceButtonsEnabled.image = Boolean(imageEnabled)
    resourceButtonsEnabled.playback = Boolean(playbackEnabled)
    // Keep the Summernote-compatible global contract used by existing tests and
    // any embedding code while the Tiptap NodeView reads the explicit flag.
    window.__dvnTiptapVoicePlaybackEnabled = resourceButtonsEnabled.playback
    window.global_isRecording = !resourceButtonsEnabled.playback
    toolbar.setResourceButtonsEnabled(resourceButtonsEnabled.voice, resourceButtonsEnabled.image)
    window.dispatchEvent(new CustomEvent('dvn-tiptap-playback-enabled-changed', {
      detail: { enabled: resourceButtonsEnabled.playback },
    }))
  }
}

// 暴露聚焦接口：QML 侧把 WebEngineView 键盘焦点移入后调用，把光标放进 ProseMirror 编辑器
window._dvnTiptapFocus = function () {
  editor.commands.focus('end')
  // Qt/Chromium 可能异步弹出输入法，参照 release/snipe 6897ab1f 增加延迟兜底
  ;[0, 80, 200].forEach((delay) => {
    setTimeout(() => {
      if (tiptapBridge?.jsCallHideInputMethod) {
        tiptapBridge.jsCallHideInputMethod()
      }
    }, delay)
  })
}

document.addEventListener('mousedown', function (event) {
  if (shouldFocusEditorOnDocumentMouseDown(event.target, event.button)) {
    editor.commands.focus('end')
  }
})

// 用户点击编辑区正文时重新请求显示软键盘。
function shouldRequestInputMethodByUserClick(event) {
  if ((event.type === 'mouseup' || event.type === 'pointerup')
      && typeof event.button === 'number'
      && event.button !== 0) {
    return false
  }
  if (event.target && event.target.closest) {
    return event.target.closest('.voiceBox, img, button, a, input, textarea, select') === null
  }
  return true
}

function requestInputMethodByUserClick(event) {
  if (!shouldRequestInputMethodByUserClick(event)) {
    return
  }
  if (tiptapBridge?.jsCallShowInputMethod) {
    tiptapBridge.jsCallShowInputMethod()
  }
}

editor.view.dom.addEventListener('pointerup', requestInputMethodByUserClick)
editor.view.dom.addEventListener('mouseup', requestInputMethodByUserClick)
editor.view.dom.addEventListener('touchend', requestInputMethodByUserClick)

bindTiptapChannel(editor, undefined, {
  onUiStrings: (json) => {
    Object.assign(uiStrings, normalizeTiptapUiStrings(json))
    titleInput.setAttribute('aria-label', uiStrings.noteTitle)
    appElement.dataset.emptyPlaceholder = uiStrings.bodyPlaceholder
    editor.view.dom.dataset.emptyPlaceholder = uiStrings.bodyPlaceholder
    mountToolbar()
  },
  onFontList: (fonts, defaultFont) => toolbar.setFontList(fonts, defaultFont),
  beforeInsertImage: () => resourceInsertionSelection.restoreAndConsume(),
  clearResourceInsertionSelection: () => resourceInsertionSelection.clear(),
}).then((bridge) => {
  tiptapBridge = bridge
  loadNoteTitle(bridge.currentNoteId, bridge.currentNoteTitle)
  if (bridge.currentNoteChanged?.connect) {
    bridge.currentNoteChanged.connect((noteId, title) => loadNoteTitle(noteId, title))
  }
  // 注入 voice 桥，连接 voice 运行态信号分发
  setVoiceBridge(bridge)
  // bridge 就绪后补发绑定完成前缓存的首次点击。
  if (pendingPickImage) {
    pendingPickImage = false
    bridge.jsRequestPickImage?.()
  }
  if (pendingRecordVoice) {
    pendingRecordVoice = false
    bridge.jsRequestRecordVoice?.()
  }
  // 粘贴：剪贴板图片落盘往返、远程图片阻止
  setupImagePaste(editor, bridge, {
    captureInsertionSelection: () => resourceInsertionSelection.capture(),
  })
  // 双击查看原图、右键菜单（查看原图 / 删除）
  setupImageViewAndMenu(editor, bridge)
})
