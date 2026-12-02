// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

import { Extension } from '@tiptap/core'
import { Plugin, TextSelection } from '@tiptap/pm/state'

import {
  isInListItem,
  indentSelectedPlainTextBlocks,
  joinParagraphBackwardIntoPreviousList,
  joinParagraphForwardIntoCurrentList,
  joinAdjacentSameTypeLists,
  liftActiveListItem,
  normalizeWholeDocumentSelection,
  selectionCoversListItems,
  sinkActiveListItem,
} from './list-behavior.js'

const LIST_ITEM_TYPES = new Set(['listItem', 'taskItem'])
const TEXTBLOCK_TYPES = new Set(['paragraph', 'heading'])
const LIST_TYPES = new Set(['bulletList', 'orderedList', 'taskList'])
const MAX_LIST_NESTING_DEPTH = 3
const PLAIN_TEXT_TAB = '\u00a0'.repeat(4)

function insertPlainText(editor, from, to = from) {
  const tr = editor.state.tr.insertText(PLAIN_TEXT_TAB, from, to)
  tr.setSelection(TextSelection.create(tr.doc, from + PLAIN_TEXT_TAB.length))
  editor.view.dispatch(tr.scrollIntoView())
  return true
}

// 普通段落中的空光标按 Tab，在当前光标处插入纯文本缩进。
// 与旧版 Summernote 一致，不限制光标必须在行首，因此同一位置可以连续 Tab。
// 列表内空光标仍继续走列表层级缩进，不能插入 NBSP。
function insertParagraphIndent(editor) {
  const { selection } = editor.state
  if (!selection.empty || !(selection instanceof TextSelection)) return false

  const { $from } = selection
  if ($from.parent.type.name !== 'paragraph') return false
  if (isInListItem(editor)) return false
  return insertPlainText(editor, selection.from)
}


function hasDirectChildList(node) {
  if (!node || !Number.isFinite(node.childCount)) return false
  for (let index = 0; index < node.childCount; index += 1) {
    if (LIST_TYPES.has(node.child(index)?.type?.name)) return true
  }
  return false
}

function listItemDepthAt(doc, pos) {
  const $pos = doc.resolve(Math.min(pos + 1, doc.content.size))
  let depth = 0
  for (let index = 1; index <= $pos.depth; index += 1) {
    if (LIST_ITEM_TYPES.has($pos.node(index).type.name)) depth += 1
  }
  return depth
}

function normalizedIndentLevel(value, structuralDepth) {
  const level = Number(value)
  const maxExtraIndent = Math.max(0, MAX_LIST_NESTING_DEPTH - structuralDepth)
  if (!Number.isFinite(level) || level <= 0 || maxExtraIndent <= 0) return 0
  return Math.min(maxExtraIndent, Math.floor(level))
}

// 取消嵌套列表后，原列表项会变成顶层普通文本块。给文本块保留视觉缩进，
// 不能让它从原位置直接跳到页面最左侧；最多保留三级列表所需的两个缩进档位。
function normalizedTextblockIndentLevel(value) {
  const level = Number(value)
  if (!Number.isFinite(level) || level <= 0) return 0
  return Math.min(MAX_LIST_NESTING_DEPTH - 1, Math.floor(level))
}

function emptyListItemInfo(editor) {
  const { selection } = editor.state
  if (!selection.empty || !(selection instanceof TextSelection)) return null

  const { $from } = selection
  if ($from.parent.type.name !== 'paragraph' || $from.parent.content.size !== 0) return null

  let itemDepth = 0
  for (let depth = $from.depth; depth > 0; depth -= 1) {
    if (LIST_ITEM_TYPES.has($from.node(depth).type.name)) {
      itemDepth = depth
      break
    }
  }
  if (!itemDepth) return null

  const item = $from.node(itemDepth)
  // 光标所在空段落必须是列表项的第一个子节点。空项含下级列表时
  // childCount > 1，但仍应判定为空项——改为检查 firstChild 而非 childCount。
  if (item.firstChild !== $from.parent) return null
  const itemPos = $from.before(itemDepth)
  const structuralDepth = listItemDepthAt(editor.state.doc, itemPos)
  const indentLevel = normalizedIndentLevel(item.attrs?.dvnIndentLevel, structuralDepth)
  return {
    item,
    itemPos,
    indentLevel,
    visualDepth: Math.min(MAX_LIST_NESTING_DEPTH, structuralDepth + indentLevel),
  }
}

// 空列表项回车时按视觉层级逐级下降。混合结构下 ProseMirror 只看结构深度，
// 会把视觉三级项直接提升成一级；这里优先消减 dvnIndentLevel，再走结构反缩进。
function descendEmptyListItem(editor) {
  const info = emptyListItemInfo(editor)
  if (!info) return false

  // 空项在最高视觉层级（visualDepth <= 1）时，若该空项带下级列表，
  // Enter 应退出当前空项成为普通段落（保留下级列表），而不是新增同级项
  // （Tiptap 默认 splitListItem）。无下级列表时维持原有行为（返回 false
  // 交回 Tiptap 默认 splitListItem 新建同级空项）。
  if (info.visualDepth <= 1) {
    if (!hasDirectChildList(info.item)) return false
    const typingMarks = editor.state.storedMarks
    const descended = liftActiveListItem(editor)
    if (descended && typingMarks !== null && editor.state.selection.empty
        && editor.state.storedMarks !== typingMarks) {
      const tr = editor.state.tr.setStoredMarks(typingMarks)
      tr.setMeta('addToHistory', false)
      editor.view.dispatch(tr)
    }
    return descended
  }

  // splitListItem 为下一项设置的 storedMarks 代表用户仍在使用的文字格式。
  // 空项继续回车反缩进时，无论只改视觉层级还是通过 liftListItem 改结构，
  // 都不能把这种待输入格式当成空项的格式而清除。
  const typingMarks = editor.state.storedMarks
  let descended = false
  if (info.indentLevel > 0) {
    const tr = editor.state.tr.setNodeMarkup(info.itemPos, undefined, {
      ...info.item.attrs,
      dvnIndentLevel: info.indentLevel - 1,
    })
    editor.view.dispatch(tr.scrollIntoView())
    descended = true
  } else {
    descended = liftActiveListItem(editor)
  }

  // liftListItem 及其结构归一化会重建选区，不能只在最初的改属性事务
  // 设置 marks；应当在整次缩进结束后恢复，且不产生独立的 Undo 步骤。
  if (descended && typingMarks !== null && editor.state.selection.empty
      && editor.state.storedMarks !== typingMarks) {
    const tr = editor.state.tr.setStoredMarks(typingMarks)
    tr.setMeta('addToHistory', false)
    editor.view.dispatch(tr)
  }
  return descended
}

// 统一列表/待办列表键盘缩进规则：Tab 最多进入三层，Shift+Tab 反缩进。
export const ListNestingGuard = Extension.create({
  name: 'listNestingGuard',
  priority: 1000,

  addGlobalAttributes() {
    const indentAttribute = {
      default: 0,
      parseHTML: (element) => Number(element.getAttribute('data-dvn-indent-level')) || 0,
      renderHTML: (attributes) => {
        const level = Number(attributes.dvnIndentLevel) || 0
        return level > 0 ? { 'data-dvn-indent-level': String(level) } : {}
      },
    }
    return [
      {
        types: ['listItem', 'taskItem'],
        attributes: { dvnIndentLevel: indentAttribute },
      },
      {
        types: [...TEXTBLOCK_TYPES],
        attributes: { dvnIndentLevel: indentAttribute },
      },
    ]
  },


  addProseMirrorPlugins() {
    return [new Plugin({
      appendTransaction: (transactions, _oldState, newState) => {
        if (!transactions.some((transaction) => transaction.docChanged)) return null
        if (transactions.some((transaction) => transaction.getMeta('dvnPreserveVisualDepth'))) return null

        let tr = null
        newState.doc.descendants((node, pos) => {
          let nextIndentLevel = null
          if (LIST_ITEM_TYPES.has(node.type.name)) {
            nextIndentLevel = normalizedIndentLevel(
              node.attrs?.dvnIndentLevel,
              listItemDepthAt(newState.doc, pos),
            )
          } else if (TEXTBLOCK_TYPES.has(node.type.name)) {
            nextIndentLevel = normalizedTextblockIndentLevel(node.attrs?.dvnIndentLevel)
          }
          if (nextIndentLevel == null) return true
          if ((Number(node.attrs?.dvnIndentLevel) || 0) === nextIndentLevel) return true

          tr ||= newState.tr
          tr.setNodeMarkup(pos, undefined, {
            ...node.attrs,
            dvnIndentLevel: nextIndentLevel,
          })
          return true
        })

        // 全局只合并同父级、同视觉层级的相邻同类列表。不能在这里做
        // “深层相邻列表挂回”：用户取消嵌套项的过程中，文档本来就会短暂
        // 呈现扁平结构，过早归一会把待取消的项重新挂回父级。
        tr ||= newState.tr
        joinAdjacentSameTypeLists(tr)

        return tr.docChanged ? tr : null
      },
    })]
  },

  addKeyboardShortcuts() {
    return {
      // 入口门槛不能用 isInListItem()：全选 / 拖选全文后，文档首块可能已经是
      // 被反缩进踢出列表的普通段落，$from 不在 listItem 里，但选区仍然覆盖着
      // 一批列表项，必须继续处理，否则第一次 Shift+Tab 之后就再也按不动。
      Tab: () => {
        normalizeWholeDocumentSelection(this.editor)

        // 非空文本选区必须按块分流，不能先删除选区再插入 NBSP：
        // - 普通段落：保留正文，给每个选中段落加文本缩进；
        // - 列表项：允许无父项的视觉游离项，每个选中项按快照各升一级；
        // - 混合选区：列表项和普通段落分别处理。
        const { selection } = this.editor.state
        if (!selection.empty && selection instanceof TextSelection) {
          const plainIndented = indentSelectedPlainTextBlocks(this.editor, PLAIN_TEXT_TAB)
          const coversListItems = selectionCoversListItems(this.editor)
          if (coversListItems) sinkActiveListItem(this.editor)
          if (plainIndented || coversListItems) return true
        }

        // 空光标：普通段落行首/空段落插入纯文本缩进；列表内仍执行列表缩进。
        if (insertParagraphIndent(this.editor)) return true

        // 上游列表范围选区的入口判断必须保留：全选/拖选后，$from 可能已不在
        // listItem 内，但选区仍覆盖列表项。
        if (!isInListItem(this.editor) && !selectionCoversListItems(this.editor)) return false
        return sinkActiveListItem(this.editor)
      },
      'Shift-Tab': () => {
        normalizeWholeDocumentSelection(this.editor)
        if (!isInListItem(this.editor) && !selectionCoversListItems(this.editor)) return false
        return liftActiveListItem(this.editor)
      },
      Enter: () => descendEmptyListItem(this.editor),
      // 行首 Backspace 与 Shift+Tab 同语义：逐级反缩进，一级时退出列表
      // （变成普通文本块）。旧实现走 core Keymap 的 joinBackward，会把当前项
      // 并进上一个列表项、生成“一个 listItem 多个段落”的结构，于是无论按多少
      // 次都降不到一级、也取消不掉列表属性。
      // 只在“无选区 + 光标已在文本块行首”时接管，行内删除仍交回默认行为。
      // Delete 方向与 Backspace 对称：光标在列表末项文本末尾时，ProseMirror 默认
      // joinForward 会把紧随其后的普通段落包成新的列表项，空段落场景表现为“多出
      // 一个空项再消失”，待办列表还会凭空多出一条未勾选项。这里改为把后一段落
      // 直接并入当前项（空段落即删除该空行），保持三种列表行为一致。
      Delete: () => joinParagraphForwardIntoCurrentList(this.editor),
      Backspace: () => {
        if (!isInListItem(this.editor)) {
          // 紧跟列表块之后的普通段落：行首 Backspace 并入上一个列表项（删除该行），
          // 不再让 ProseMirror 默认的 joinBackward 把它重新包成列表项。
          return joinParagraphBackwardIntoPreviousList(this.editor)
        }
        const { selection } = this.editor.state
        if (!selection.empty || selection.$from.parentOffset !== 0) return false
        // 刚由输入规则（"- " / "1. " 等）生成的列表：优先撤销输入规则，
        // 否则会把刚生成的列表项直接弹成段落，用户看不到自己输入的记号。
        if (this.editor.commands.undoInputRule()) return true
        return liftActiveListItem(this.editor)
      },
    }
  },
})
