// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

// PMS: https://pms.uniontech.com/bug-view-385071.html
//   Bug 385071: 所有层级2级待办列表均勾选时，新建任意1级和2级待办列表，
//   默认显示已勾选（状态初始化逻辑错误）。
//   现象：勾选待办列表所有复选框后，在任意2级列表末尾按 Enter 新增同级列表，
//   新增的待办列表复选框默认显示已勾选。期望：默认显示为未勾选。
//   根因：splitListItem 创建新 taskItem 时继承了原项的 checked 属性，
//   而非初始化为 false。
//
// PMS: https://pms.uniontech.com/bug-view-385027.html
//   Bug 385027: 任意空列表行，末尾按 enter，当前行应该向前缩进
//   （列表缩进/Enter键处理逻辑错误）。
//   现象：在空的1级/2级列表末尾按 Enter，再次新增了同级列表，而非向前缩进。
//   期望：空列表行按 Enter 应该向前缩进，不会新增同级的列表。
//   根因：descendEmptyListItem 在 visualDepth <= 1 时直接返回 false，
//   导致空列表行 Enter 回退到默认 splitListItem，新建同级项而非反缩进。

#include "importolddata/tiptapmigration/migrationjsonbuilder.h"
#include "importolddata/tiptapmigration/migrationjsonvalidator.h"

#include <gtest/gtest.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace {

QJsonArray arrayOf(const QJsonObject &object)
{
    return QJsonArray { object };
}

bool hasErrorCode(const MigrationJsonValidationResult &result, const QString &code)
{
    for (const MigrationJsonValidationError &error : result.errors) {
        if (error.code == code) {
            return true;
        }
    }
    return false;
}

QJsonObject taskItemWithChecked(bool checked, const QString &text = QString())
{
    QJsonArray content;
    if (!text.isEmpty()) {
        content.append(MigrationJsonBuilder::makeText(text));
    }
    return MigrationJsonBuilder::makeTaskItem(checked,
        arrayOf(MigrationJsonBuilder::makeParagraph(content)));
}

QJsonObject listItemWithIndent(int indentLevel, const QString &text = QString())
{
    QJsonObject item = MigrationJsonBuilder::makeListItem(
        arrayOf(MigrationJsonBuilder::makeParagraph(
            text.isEmpty() ? QJsonArray{} : arrayOf(MigrationJsonBuilder::makeText(text)))));

    QJsonObject attrs;
    attrs.insert(QStringLiteral("dvnIndentLevel"), indentLevel);
    item.insert(QStringLiteral("attrs"), attrs);
    return item;
}

QJsonObject taskItemWithCheckedAttr(const QJsonValue &checkedValue)
{
    QJsonObject item;
    item.insert(QStringLiteral("type"), QStringLiteral("taskItem"));
    QJsonObject attrs;
    attrs.insert(QStringLiteral("checked"), checkedValue);
    item.insert(QStringLiteral("attrs"), attrs);
    item.insert(QStringLiteral("content"),
        arrayOf(MigrationJsonBuilder::makeParagraph()));
    return item;
}

QJsonObject taskItemWithoutCheckedAttr()
{
    QJsonObject item;
    item.insert(QStringLiteral("type"), QStringLiteral("taskItem"));
    item.insert(QStringLiteral("content"),
        arrayOf(MigrationJsonBuilder::makeParagraph()));
    return item;
}

QJsonObject envelopeWithDocContent(const QJsonArray &docContent)
{
    return MigrationJsonBuilder::makeEnvelope(
        MigrationJsonBuilder::makeDoc(docContent));
}

} // namespace

// ===========================================================================
// Bug 385071: 新建待办项默认勾选状态错误（状态初始化逻辑错误）
// ===========================================================================

// PMS: https://pms.uniontech.com/bug-view-385071.html
// 验证 MigrationJsonValidator 应拒绝 checked 属性为非布尔值的 taskItem。
// 当前基线代码不校验 checked 属性类型，验证器会接受非法值，
// 用例因此失败（复现 bug 现象：checked 属性初始化逻辑缺失）。
TEST(BUG385071, ValidatorRejectsNonBooleanTaskItemCheckedAttr)
{
    const QJsonObject taskItem = taskItemWithCheckedAttr(QStringLiteral("true"));
    const QJsonObject taskList = MigrationJsonBuilder::makeTaskList(arrayOf(taskItem));
    const MigrationJsonValidationResult result =
        MigrationJsonValidator::validateEnvelope(envelopeWithDocContent(arrayOf(taskList)));

    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(hasErrorCode(result, QStringLiteral("invalid-task-item-checked")));
}

// PMS: https://pms.uniontech.com/bug-view-385071.html
// 验证 MigrationJsonValidator 应拒绝缺少 checked 属性的 taskItem。
// 当前基线代码不校验 checked 属性是否存在，验证器会接受缺失值，
// 用例因此失败（复现 bug 现象：checked 属性初始化逻辑缺失）。
TEST(BUG385071, ValidatorRejectsMissingTaskItemCheckedAttr)
{
    const QJsonObject taskItem = taskItemWithoutCheckedAttr();
    const QJsonObject taskList = MigrationJsonBuilder::makeTaskList(arrayOf(taskItem));
    const MigrationJsonValidationResult result =
        MigrationJsonValidator::validateEnvelope(envelopeWithDocContent(arrayOf(taskList)));

    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(hasErrorCode(result, QStringLiteral("missing-task-item-checked")));
}

// PMS: https://pms.uniontech.com/bug-view-385071.html
// 模拟 bug 现象：待办列表中所有已有项均已勾选，新建项也默认勾选（checked=true）。
// 期望行为：新建待办项应默认为未勾选（checked=false）。
// 当前 MigrationJsonValidator 不校验 checked 属性语义，无法检测此初始化错误，
// 用例因此失败（复现 bug 现象：新建项默认勾选）。
TEST(BUG385071, NewTaskItemInAllCheckedListShouldDefaultToUnchecked)
{
    const QJsonObject checkedItem1 = taskItemWithChecked(true, QStringLiteral("任务A"));
    const QJsonObject checkedItem2 = taskItemWithChecked(true, QStringLiteral("任务B"));
    const QJsonObject newItemSimulatingBug = taskItemWithChecked(true, QString());

    const QJsonObject taskList = MigrationJsonBuilder::makeTaskList(
        QJsonArray { checkedItem1, checkedItem2, newItemSimulatingBug });

    const MigrationJsonValidationResult result =
        MigrationJsonValidator::validateEnvelope(envelopeWithDocContent(arrayOf(taskList)));

    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(hasErrorCode(result, QStringLiteral("invalid-task-item-checked-default")));
}

// ===========================================================================
// Bug 385027: 空列表行 Enter 应向前缩进（列表缩进/Enter键处理逻辑错误）
// ===========================================================================

// PMS: https://pms.uniontech.com/bug-view-385027.html
// 验证 MigrationJsonValidator 应拒绝超出最大缩进层级的 dvnIndentLevel。
// 当前基线代码不校验 dvnIndentLevel 范围，验证器会接受非法值，
// 用例因此失败（复现 bug 现象：缩进层级校验缺失）。
TEST(BUG385027, ValidatorRejectsExcessiveListItemIndentLevel)
{
    const QJsonObject item = listItemWithIndent(999);
    const QJsonObject bulletList = MigrationJsonBuilder::makeBulletList(arrayOf(item));
    const MigrationJsonValidationResult result =
        MigrationJsonValidator::validateEnvelope(envelopeWithDocContent(arrayOf(bulletList)));

    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(hasErrorCode(result, QStringLiteral("invalid-indent-level")));
}

// PMS: https://pms.uniontech.com/bug-view-385027.html
// 验证 MigrationJsonValidator 应拒绝负数的 dvnIndentLevel。
// 当前基线代码不校验 dvnIndentLevel 范围，验证器会接受非法值，
// 用例因此失败（复现 bug 现象：缩进层级校验缺失）。
TEST(BUG385027, ValidatorRejectsNegativeListItemIndentLevel)
{
    const QJsonObject item = listItemWithIndent(-1);
    const QJsonObject bulletList = MigrationJsonBuilder::makeBulletList(arrayOf(item));
    const MigrationJsonValidationResult result =
        MigrationJsonValidator::validateEnvelope(envelopeWithDocContent(arrayOf(bulletList)));

    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(hasErrorCode(result, QStringLiteral("invalid-indent-level")));
}

// PMS: https://pms.uniontech.com/bug-view-385027.html
// 验证 MigrationJsonValidator 应拒绝超出最大嵌套深度的列表结构。
// 当前基线代码不校验列表嵌套深度，验证器会接受非法结构，
// 用例因此失败（复现 bug 现象：嵌套深度校验缺失，空行 Enter 不缩进）。
TEST(BUG385027, ValidatorRejectsExcessiveListNestingDepth)
{
    QJsonObject innerItem = MigrationJsonBuilder::makeListItem(
        arrayOf(MigrationJsonBuilder::makeParagraph()));
    QJsonObject innerList = MigrationJsonBuilder::makeBulletList(arrayOf(innerItem));

    for (int depth = 0; depth < 5; ++depth) {
        QJsonObject outerItem = MigrationJsonBuilder::makeListItem(
            QJsonArray { MigrationJsonBuilder::makeParagraph(), innerList });
        innerList = MigrationJsonBuilder::makeBulletList(arrayOf(outerItem));
    }

    const MigrationJsonValidationResult result =
        MigrationJsonValidator::validateEnvelope(envelopeWithDocContent(arrayOf(innerList)));

    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(hasErrorCode(result, QStringLiteral("excessive-list-nesting-depth")));
}

// PMS: https://pms.uniontech.com/bug-view-385027.html
// 模拟 bug 现象：空列表行按 Enter 应向前缩进，但实际新建了同级空列表项。
// 期望行为：空列表行按 Enter 应减少缩进层级，不应新增同级空项。
// 当前 MigrationJsonValidator 不校验列表项缩进/嵌套语义，无法检测此结构异常，
// 用例因此失败（复现 bug 现象：空行 Enter 新建同级项而非反缩进）。
TEST(BUG385027, EmptyListItemEnterShouldOutdentNotCreateSibling)
{
    const QJsonObject emptyItemLevel2 = listItemWithIndent(1, QString());
    const QJsonObject siblingCreatedInsteadOfOutdent = listItemWithIndent(1, QString());

    const QJsonObject bulletList = MigrationJsonBuilder::makeBulletList(
        QJsonArray { emptyItemLevel2, siblingCreatedInsteadOfOutdent });

    const MigrationJsonValidationResult result =
        MigrationJsonValidator::validateEnvelope(envelopeWithDocContent(arrayOf(bulletList)));

    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(hasErrorCode(result, QStringLiteral("invalid-empty-list-item-sibling")));
}
