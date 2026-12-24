// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

import assert from 'node:assert/strict'
import test from 'node:test'
import { Window } from 'happy-dom'
import { Editor } from '@tiptap/core'
import { createTiptapExtensions } from '../src/runtime/tiptap-extensions.js'
import { createFormatToolbar } from '../src/runtime/format-toolbar.js'
import { createEmptyDoc } from '../src/schema/document-envelope.js'

function setup() {
  const window = new Window()
  for (const [name, value] of Object.entries({
    window, document: window.document, navigator: window.navigator,
    Node: window.Node, Element: window.Element, HTMLElement: window.HTMLElement,
    DocumentFragment: window.DocumentFragment, Event: window.Event,
    CustomEvent: window.CustomEvent, MutationObserver: window.MutationObserver,
    getComputedStyle: window.getComputedStyle.bind(window),
    requestAnimationFrame: (cb) => setTimeout(cb, 0), cancelAnimationFrame: clearTimeout,
  })) Object.defineProperty(globalThis, name, { value, writable: true, configurable: true })
  const element = document.createElement('div')
  document.body.appendChild(element)
  const editor = new Editor({ element, extensions: createTiptapExtensions(), content: createEmptyDoc() })
  const host = document.createElement('div')
  host.id = 'toolbar-host'
  document.body.appendChild(host)
  const toolbar = createFormatToolbar(editor, host)
  return { editor, host, toolbar, window }
}

for (const [control, selector] of [
  ['heading', '.tiptap-select-heading'],
  ['fontFamily', '.tiptap-select-fontFamily'],
  ['fontSize', '.tiptap-select-fontSize'],
]) {
  test(`${control} dropdown closes when note id changes`, () => {
    const { editor, host, toolbar } = setup()
    toolbar.setNoteId(1)
    host.querySelector(`${selector} .tiptap-select-button`).click()
    assert.equal(host.querySelector(selector).classList.contains('is-open'), true)
    toolbar.setNoteId(2)
    assert.equal(host.querySelector(selector).classList.contains('is-open'), false)
    assert.equal(host.querySelector(`${selector} .tiptap-select-button`).getAttribute('aria-expanded'), 'false')
    toolbar.destroy()
    editor.destroy()
  })
}

test('overflow panel closes when note id changes', () => {
  const { editor, host, toolbar, window } = setup()
  toolbar.setNoteId(1)
  const bar = host.querySelector('[data-testid="format-toolbar"]')
  let hostWidth = 300
  Object.defineProperty(host, 'clientWidth', { configurable: true, get: () => hostWidth })
  Object.defineProperty(bar, 'scrollWidth', { configurable: true, get: () => 1200 })
  window.dispatchEvent(new window.Event('resize'))
  const more = bar.querySelector('button[data-format="more"]')
  const panel = bar.querySelector('.tiptap-overflow-panel')
  assert.ok(more && panel)
  more.click()
  assert.equal(panel.classList.contains('is-open'), true)
  toolbar.setNoteId(2)
  assert.equal(panel.classList.contains('is-open'), false)
  assert.equal(more.getAttribute('aria-expanded'), 'false')
  toolbar.destroy()
  editor.destroy()
})
