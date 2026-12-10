// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

import assert from 'node:assert/strict'
import test from 'node:test'
import { Window } from 'happy-dom'
import { installVoicePlaybackSpaceShortcut } from '../src/runtime/voice-playback-shortcut.js'

function setup() {
  const window = new Window()
  const document = window.document
  for (const [name, value] of Object.entries({
    window,
    document,
    Node: window.Node,
    Element: window.Element,
    HTMLElement: window.HTMLElement,
  })) {
    Object.defineProperty(globalThis, name, { value, writable: true, configurable: true })
  }
  const editorDom = document.createElement('div')
  editorDom.className = 'ProseMirror'
  const paragraph = document.createElement('p')
  editorDom.appendChild(paragraph)

  const voiceBox = document.createElement('div')
  voiceBox.className = 'voiceInfoBox'
  voiceBox.setAttribute('data-type', 'voice-block')
  const playback = document.createElement('div')
  playback.className = 'voicePlayback play'
  const button = document.createElement('button')
  button.className = 'voiceBtn'
  playback.appendChild(button)
  voiceBox.appendChild(playback)
  editorDom.appendChild(voiceBox)
  document.body.appendChild(editorDom)

  const editor = { view: { dom: editorDom }, state: { selection: { node: { type: { name: 'paragraph' } } } } }
  const previousEnabled = window.__dvnTiptapVoicePlaybackEnabled
  window.__dvnTiptapVoicePlaybackEnabled = true
  let clicks = 0
  button.addEventListener('click', () => { clicks += 1 })
  const uninstall = installVoicePlaybackSpaceShortcut(editor, document)
  return {
    window,
    document,
    editorDom,
    paragraph,
    button,
    selectVoice() { editor.state.selection = { node: { type: { name: 'voiceBlock' } } } },
    get clicks() { return clicks },
    cleanup() {
      uninstall()
      if (previousEnabled === undefined) delete window.__dvnTiptapVoicePlaybackEnabled
      else window.__dvnTiptapVoicePlaybackEnabled = previousEnabled
      window.close()
    },
  }
}

function spaceEvent(window, repeat = false) {
  return new window.KeyboardEvent('keydown', {
    key: ' ',
    code: 'Space',
    bubbles: true,
    cancelable: true,
    repeat,
  })
}

test('Space in ordinary text is not intercepted by playback shortcut', () => {
  const ctx = setup()
  try {
    ctx.paragraph.focus()
    const event = spaceEvent(ctx.window)
    ctx.paragraph.dispatchEvent(event)
    assert.equal(event.defaultPrevented, false)
    assert.equal(ctx.clicks, 0)
  } finally {
    ctx.cleanup()
  }
})

test('Space toggles playback when a voice block is selected', () => {
  const ctx = setup()
  try {
    ctx.selectVoice()
    const event = spaceEvent(ctx.window)
    ctx.editorDom.dispatchEvent(event)
    assert.equal(event.defaultPrevented, true)
    assert.equal(ctx.clicks, 1)
  } finally {
    ctx.cleanup()
  }
})

test('holding Space does not repeatedly toggle playback', () => {
  const ctx = setup()
  try {
    ctx.selectVoice()
    ctx.editorDom.dispatchEvent(spaceEvent(ctx.window))
    const repeated = spaceEvent(ctx.window, true)
    ctx.editorDom.dispatchEvent(repeated)
    assert.equal(ctx.clicks, 1)
    assert.equal(repeated.defaultPrevented, true)
  } finally {
    ctx.cleanup()
  }
})
