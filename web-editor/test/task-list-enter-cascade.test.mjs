// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

// 回归测试：Enter 创建待办项不继承 checked 状态；加载和后续勾选操作仍保持父项归一化。

import assert from 'node:assert/strict'
import test from 'node:test'
import { Window } from 'happy-dom'
import { Editor } from '@tiptap/core'
import { createTiptapExtensions } from '../src/runtime/tiptap-extensions.js'
import { createEmptyDoc } from '../src/schema/document-envelope.js'

function defineGlobal(name, value) {
  Object.defineProperty(globalThis, name, {
    value,
    writable: true,
    configurable: true,
  })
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
  defineGlobal('CustomEvent', window.CustomEvent)
  defineGlobal('MutationObserver', window.MutationObserver)
  defineGlobal('getComputedStyle', window.getComputedStyle.bind(window))
  defineGlobal('requestAnimationFrame', (cb) => setTimeout(cb, 0))
  defineGlobal('cancelAnimationFrame', (id) => clearTimeout(id))
  return window
}

function createEditor() {
  const window = setupDom()
  const element = document.createElement('div')
  document.body.appendChild(element)
  const editor = new Editor({
    element,
    extensions: createTiptapExtensions(),
    content: createEmptyDoc(),
  })
  return { editor, window }
}

function markEditorFocused(editor) {
  editor.isFocused = true
}

function pressKey(editor, window, key, options = {}) {
  const event = new window.KeyboardEvent('keydown', {
    key,
    bubbles: true,
    cancelable: true,
    ...options,
  })
  editor.view.dom.dispatchEvent(event)
  return event
}

function pressEnter(editor, window) {
  return pressKey(editor, window, 'Enter')
}

function findTextEndPosition(editor, text) {
  let found = null
  editor.state.doc.descendants((node, pos) => {
    if (node.isText && node.text === text) {
      found = pos + node.nodeSize
      return false
    }
    return true
  })
  if (found == null) throw new Error(`text not found: ${text}`)
  return found
}

function findTaskItemPositions(editor, predicate) {
  const positions = []
  editor.state.doc.descendants((node, pos) => {
    if (node.type.name === 'taskItem' && (!predicate || predicate(node))) {
      positions.push({ pos, node })
    }
    return true
  })
  return positions
}

// ── 测试 1：Enter 新建待办项不继承 checked 状态 ──

test('PMS385071 rollback: Enter on task item with all children checked creates checked item', () => {
  const { editor, window } = createEditor()
  // 结构：
  // taskList
  //   taskItem(parent, checked=true)
  //     paragraph("parent")
  //     taskList
  //       taskItem(child, checked=true)
  //         paragraph("child")
  editor.commands.setContent({
    type: 'doc',
    content: [{
      type: 'taskList',
      content: [{
        type: 'taskItem',
        attrs: { checked: true },
        content: [
          { type: 'paragraph', content: [{ type: 'text', text: 'parent' }] },
          { type: 'taskList', content: [{
            type: 'taskItem',
            attrs: { checked: true },
            content: [{ type: 'paragraph', content: [{ type: 'text', text: 'child' }] }],
          }] },
        ],
      }],
    }],
  })
  markEditorFocused(editor)
  editor.chain().focus().setTextSelection(findTextEndPosition(editor, 'parent')).run()

  pressEnter(editor, window)

  // 回滚 e714348d 后：新项接管全部 checked 子项，必须在 Enter 事务内立即 checked。
  const items = findTaskItemPositions(editor)
  const newItem = items.find((item) => {
    if (item.node.textContent === 'parent') return false
    let hasSubList = false
    item.node.forEach((child) => {
      if (child.type.name === 'taskList') hasSubList = true
    })
    return hasSubList
  })
  assert.ok(newItem, 'new split item with inherited child list should exist')
  assert.equal(newItem.node.attrs.checked, true,
    'new split item must immediately normalize to checked from inherited checked children')
  editor.destroy()
})

// ── 测试 1b：加载已有待办时，父项仍按子项状态归一化 ──
test('PMS385071 loading nested task items still normalizes the parent checked state', () => {
  const { editor } = createEditor()
  editor.commands.setContent({
    type: 'doc',
    content: [{
      type: 'taskList',
      content: [{
        type: 'taskItem',
        attrs: { checked: false },
        content: [
          { type: 'paragraph', content: [{ type: 'text', text: 'parent' }] },
          { type: 'taskList', content: [{
            type: 'taskItem',
            attrs: { checked: true },
            content: [{ type: 'paragraph', content: [{ type: 'text', text: 'child' }] }],
          }] },
        ],
      }],
    }],
  })

  const parent = findTaskItemPositions(editor).find((item) => item.node.textContent === 'parentchild')
  assert.ok(parent, 'parent task item should exist')
  assert.equal(parent.node.attrs.checked, true,
    'loaded parent should still normalize when all children are checked')
  editor.destroy()
})

// ── 测试 3：后续勾选子项时父项状态仍能正确级联 ──

test('PMS385071 subsequent child checkbox toggle cascades to parent after initial split skip', () => {
  const { editor, window } = createEditor()
  // 结构：
  // taskList
  //   taskItem(parent, checked=true)
  //     paragraph("parent")
  //     taskList
  //       taskItem(child, checked=true)
  //         paragraph("child")
  editor.commands.setContent({
    type: 'doc',
    content: [{
      type: 'taskList',
      content: [{
        type: 'taskItem',
        attrs: { checked: true },
        content: [
          { type: 'paragraph', content: [{ type: 'text', text: 'parent' }] },
          { type: 'taskList', content: [{
            type: 'taskItem',
            attrs: { checked: true },
            content: [{ type: 'paragraph', content: [{ type: 'text', text: 'child' }] }],
          }] },
        ],
      }],
    }],
  })
  markEditorFocused(editor)

  // 步骤 1：在 parent 末尾按 Enter 创建新项（splitListItem 会将子列表移到新项）
  // 回滚 e714348d 后，新项会在同一个事务内按继承子项立即归一化为 checked=true
  editor.chain().focus().setTextSelection(findTextEndPosition(editor, 'parent')).run()
  pressEnter(editor, window)

  // 新项继承了子列表，其直接文本为空但包含子任务项
  // 新项 checked 必须为 false（事务标记跳过了本次级联）
  // 区分新项与子项：新项拥有子任务列表（即其后代包含 taskItem），子项是叶子
  const itemsAfterSplit = findTaskItemPositions(editor)
  const parentItem = itemsAfterSplit.find((item) => item.node.textContent === 'parent')
  assert.ok(parentItem, 'original parent task item should exist')
  // 叶子 taskItem（无子任务列表）
  const leafChild = itemsAfterSplit.find((item) => {
    if (item.node.textContent !== 'child') return false
    let hasSubList = false
    item.node.forEach((child) => {
      if (child.type.name === 'taskList') hasSubList = true
    })
    return !hasSubList
  })
  assert.ok(leafChild, 'leaf child task item should exist')
  // 新项：拥有子任务列表的 taskItem
  const newItem = itemsAfterSplit.find((item) => {
    if (item.node.textContent === 'parent') return false
    let hasSubList = false
    item.node.forEach((child) => {
      if (child.type.name === 'taskList') hasSubList = true
    })
    return hasSubList
  })
  assert.ok(newItem, 'new task item (with child sub-list) should exist')
  assert.equal(newItem.node.attrs.checked, true,
    'new item must immediately inherit checked state from all checked children')

  // 步骤 2：后续事务中取消勾选子项，验证父项继续按子项状态归一化
  editor.chain().focus().setTaskChecked(false, leafChild.pos).run()

  // 新项（子项的父）的 checked 应变为 false（唯一子项已取消勾选）
  const itemsAfterToggle = findTaskItemPositions(editor)
  const newItemAfterToggle = itemsAfterToggle.find((item) => {
    if (item.node.textContent === 'parent') return false
    let hasSubList = false
    item.node.forEach((child) => {
      if (child.type.name === 'taskList') hasSubList = true
    })
    return hasSubList
  })
  assert.ok(newItemAfterToggle, 'new parent task item should still exist after toggle')
  assert.equal(newItemAfterToggle.node.attrs.checked, false,
    'new parent should be unchecked after its only child is unchecked')
  editor.destroy()
})
