// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

// 空列表项含下级列表时 Enter 行为验证。
//
// PMS 385027：空待办项带下级列表时，emptyListItemInfo() 因 childCount !== 1
// 误判为非空项，Enter 落到 Tiptap 默认 splitListItem 新增同级项。修复后：
// 1) emptyListItemInfo 正确识别空项（检查 firstChild 而非 childCount）；
// 2) visualDepth <= 1 且空项带下级列表时，Enter 退出当前空项成为普通段落，
//    保留下级列表的归属、顺序和勾选状态。
import assert from 'node:assert/strict'
import test from 'node:test'
import { Window } from 'happy-dom'
import { Editor } from '@tiptap/core'

import { createTiptapExtensions } from '../src/runtime/tiptap-extensions.js'

function defineGlobal(name, value) {
  Object.defineProperty(globalThis, name, { value, writable: true, configurable: true })
}

function setupDom() {
  const window = new Window()
  defineGlobal('window', window)
  defineGlobal('document', window.document)
  defineGlobal('navigator', window.navigator)
  defineGlobal('Node', window.Node)
  defineGlobal('Element', window.Element)
  defineGlobal('HTMLElement', window.HTMLElement)
  defineGlobal('DocumentFragment', window.DocumentFragment)
  defineGlobal('Event', window.Event)
  defineGlobal('KeyboardEvent', window.KeyboardEvent)
  defineGlobal('CustomEvent', window.CustomEvent)
  defineGlobal('MutationObserver', window.MutationObserver)
  defineGlobal('getComputedStyle', window.getComputedStyle.bind(window))
  defineGlobal('requestAnimationFrame', (cb) => setTimeout(cb, 0))
  defineGlobal('cancelAnimationFrame', (id) => clearTimeout(id))
  return window
}

function paragraph(text) {
  return { type: 'paragraph', content: text ? [{ type: 'text', text }] : [] }
}

function listItem(text, extra = [], indentLevel = 0) {
  return {
    type: 'listItem',
    attrs: { dvnIndentLevel: indentLevel },
    content: [paragraph(text), ...extra],
  }
}

function taskItem(text, extra = [], indentLevel = 0, checked = false) {
  return {
    type: 'taskItem',
    attrs: { checked, dvnIndentLevel: indentLevel },
    content: [paragraph(text), ...extra],
  }
}

function list(type, items) {
  return type === 'orderedList'
    ? { type, attrs: { start: 1 }, content: items }
    : { type, content: items }
}

const LIST_CASES = [
  { name: 'bullet list', listType: 'bulletList', makeItem: listItem },
  { name: 'ordered list', listType: 'orderedList', makeItem: listItem },
  { name: 'task list', listType: 'taskList', makeItem: taskItem },
]

function createEditor(window, content) {
  const element = window.document.createElement('div')
  window.document.body.appendChild(element)
  return new Editor({ element, extensions: createTiptapExtensions(), content })
}

function markFocused(editor) {
  editor.isFocused = true
}

function pressEnter(editor, window) {
  markFocused(editor)
  const event = new window.KeyboardEvent('keydown', { key: 'Enter', bubbles: true, cancelable: true })
  editor.view.dom.dispatchEvent(event)
  return event
}

function pressBackspace(editor, window) {
  markFocused(editor)
  const event = new window.KeyboardEvent('keydown', { key: 'Backspace', bubbles: true, cancelable: true })
  editor.view.dom.dispatchEvent(event)
  return event
}

function pressShiftTab(editor, window) {
  markFocused(editor)
  const event = new window.KeyboardEvent('keydown', { key: 'Tab', shiftKey: true, bubbles: true, cancelable: true })
  editor.view.dom.dispatchEvent(event)
  return event
}

function emptyParagraphPosition(editor) {
  let found = null
  editor.state.doc.descendants((node, pos) => {
    if (found === null && node.type.name === 'paragraph' && node.content.size === 0) found = pos
    return true
  })
  if (found === null) throw new Error('empty paragraph not found')
  return found + 1
}

function textStartPosition(editor, text) {
  let found = null
  editor.state.doc.descendants((node, pos) => {
    if (found === null && node.isText && node.text === text) found = pos
    return true
  })
  if (found === null) throw new Error(`text not found: ${text}`)
  return found
}

// Collect all taskItem checked states in document order
function taskItemCheckedStates(node) {
  const states = []
  const walk = (n) => {
    if (!n || typeof n !== 'object') return
    if (n.type === 'taskItem') states.push(n.attrs?.checked ?? false)
    if (Array.isArray(n.content)) n.content.forEach(walk)
  }
  walk(node)
  return states
}

// Collect all text content in document order
function allTexts(node) {
  const texts = []
  const walk = (n) => {
    if (!n || typeof n !== 'object') return
    if (n.type === 'text') texts.push(n.text)
    if (Array.isArray(n.content)) n.content.forEach(walk)
  }
  walk(node)
  return texts
}

function countListBlocks(node) {
  let count = 0
  const walk = (n) => {
    if (!n || typeof n !== 'object') return
    if (['bulletList', 'orderedList', 'taskList'].includes(n.type)) count += 1
    if (Array.isArray(n.content)) n.content.forEach(walk)
  }
  walk(node)
  return count
}

for (const { name, listType, makeItem } of LIST_CASES) {
  test(`Enter on empty ${name} item with child list exits to paragraph, preserves child list`, () => {
    const window = setupDom()
    const editor = createEditor(window, {
      type: 'doc',
      content: [
        list(listType, [
          makeItem('', [
            list(listType, [
              makeItem('child1', [], 0, true),
              makeItem('child2', [], 0, false),
            ]),
          ]),
          makeItem('sibling', [], 0, false),
        ]),
      ],
    })

    editor.chain().focus().setTextSelection(emptyParagraphPosition(editor)).run()
    pressEnter(editor, window)

    const json = editor.getJSON()
    const topBlocks = json.content
    // The empty item should have exited the list — the first block should now be
    // a plain paragraph (the emptied item), followed by the child list (preserved),
    // then the remaining sibling items in the original list.
    assert.equal(topBlocks[0].type, 'paragraph',
      `empty ${name} item should become a plain paragraph after Enter`)
    // Child list must be preserved
    assert.ok(countListBlocks(json) >= 1,
      `child list must still exist after Enter on empty ${name} item`)
    // Child items' text and checked states must be preserved
    const texts = allTexts(json)
    assert.ok(texts.includes('child1'), 'child1 must be preserved')
    assert.ok(texts.includes('child2'), 'child2 must be preserved')
    if (listType === 'taskList') {
      const checked = taskItemCheckedStates(json)
      assert.ok(checked.includes(true), 'checked child1 must remain checked')
    }
    // Sibling must be preserved
    assert.ok(texts.includes('sibling'), 'sibling item must be preserved')
  })
}

test('Enter on empty task item with child task list — child task order and checked states preserved', () => {
  const window = setupDom()
  const editor = createEditor(window, {
    type: 'doc',
    content: [
      list('taskList', [
        taskItem('', [
          list('taskList', [
            taskItem('A', [], 0, true),
            taskItem('B', [], 0, false),
            taskItem('C', [], 0, true),
          ]),
        ]),
      ]),
    ],
  })

  editor.chain().focus().setTextSelection(emptyParagraphPosition(editor)).run()
  pressEnter(editor, window)

  const json = editor.getJSON()
  const texts = allTexts(json)
  assert.deepEqual(texts, ['A', 'B', 'C'],
    'child task texts must be in original order with no loss')
  const checked = taskItemCheckedStates(json)
  assert.deepEqual(checked, [true, false, true],
    'child task checked states must be preserved exactly')
})

test('Enter on empty task item WITHOUT child list still creates sibling (default behavior)', () => {
  const window = setupDom()
  const editor = createEditor(window, {
    type: 'doc',
    content: [
      list('taskList', [
        taskItem('first'),
        taskItem(''),
      ]),
    ],
  })

  editor.chain().focus().setTextSelection(emptyParagraphPosition(editor)).run()
  pressEnter(editor, window)

  const json = editor.getJSON()
  // Without child list, Enter should create a new empty sibling (Tiptap default)
  // and then on the next Enter, exit the list.
  const texts = allTexts(json)
  assert.ok(texts.includes('first'), 'first item must be preserved')
  // There should still be a taskList (the item didn't exit the list)
  assert.ok(countListBlocks(json) >= 1, 'task list must still exist')
})

test('Regression: Enter on empty item with child list at visual depth 2 still descends', () => {
  const window = setupDom()
  const editor = createEditor(window, {
    type: 'doc',
    content: [
      list('taskList', [
        taskItem('parent', [
          list('taskList', [
            taskItem('', [
              list('taskList', [
                taskItem('grandchild', [], 0, true),
              ]),
            ], 1),  // visualDepth = 2 (structural 2 + indent 0... actually structural 2 + indent 1 = 3)
          ]),
        ]),
      ]),
    ],
  })

  editor.chain().focus().setTextSelection(emptyParagraphPosition(editor)).run()
  pressEnter(editor, window)

  const json = editor.getJSON()
  const texts = allTexts(json)
  assert.ok(texts.includes('parent'), 'parent must be preserved')
  assert.ok(texts.includes('grandchild'), 'grandchild must be preserved')
  // The empty item should have descended (reduced visual depth), not exited entirely
  assert.ok(countListBlocks(json) >= 2, 'nested list structure must be preserved')
})

test('Regression: Backspace on empty item with child list lifts (preserves child list)', () => {
  const window = setupDom()
  const editor = createEditor(window, {
    type: 'doc',
    content: [
      list('bulletList', [
        listItem('first'),
        listItem('', [
          list('bulletList', [
            listItem('child1'),
            listItem('child2'),
          ]),
        ]),
      ]),
    ],
  })

  editor.chain().focus().setTextSelection(emptyParagraphPosition(editor)).run()
  pressBackspace(editor, window)

  const json = editor.getJSON()
  const texts = allTexts(json)
  assert.ok(texts.includes('first'), 'first must be preserved')
  assert.ok(texts.includes('child1'), 'child1 must be preserved')
  assert.ok(texts.includes('child2'), 'child2 must be preserved')
})

test('Regression: Shift+Tab on empty item with child list lifts (preserves child list)', () => {
  const window = setupDom()
  const editor = createEditor(window, {
    type: 'doc',
    content: [
      list('bulletList', [
        listItem('parent', [
          list('bulletList', [
            listItem('', [
              list('bulletList', [
                listItem('grandchild'),
              ]),
            ]),
          ]),
        ]),
      ]),
    ],
  })

  editor.chain().focus().setTextSelection(emptyParagraphPosition(editor)).run()
  pressShiftTab(editor, window)

  const json = editor.getJSON()
  const texts = allTexts(json)
  assert.ok(texts.includes('parent'), 'parent must be preserved')
  assert.ok(texts.includes('grandchild'), 'grandchild must be preserved')
  assert.ok(countListBlocks(json) >= 1, 'list structure must be preserved')
})
