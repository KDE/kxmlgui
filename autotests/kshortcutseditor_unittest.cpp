/*
    This file is part of the KDE libraries
    SPDX-FileCopyrightText: 2026 KDE Contributors

    SPDX-License-Identifier: LGPL-2.0-or-later
*/

#include <memory>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDeadlineTimer>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

#include <KLocalizedString>

#include "kactioncollection.h"
#include "kkeysequencewidget.h"
#include "kshortcutseditor.h"

static void enableTestMode()
{
    QStandardPaths::setTestModeEnabled(true);
}
Q_CONSTRUCTOR_FUNCTION(enableTestMode)

class tst_KShortcutsEditor : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void testReassignHiddenThirdShortcut();
    void testReassignPrimaryKeepsAlternateAndHidden();
    void testReassignHiddenTrimsTrailingEmptySlots();
    void testReassignMultiKeyPrefixClearsMultipleSlots();
    void testUndoRestoresStolenHiddenShortcut();
    void testCancelConflictDialogLeavesShortcutsUntouched();
    void testConflictDialogShowsActualConflictingShortcut();
    void testAllDefaultRestoresHiddenAndRemovesExtraShortcuts();
};

namespace
{
constexpr int LocalPrimaryColumn = 1;
constexpr int IdColumn = 7;

QModelIndex findActionColumnIndex(QTreeWidget *tree, const QString &actionObjectName, int column)
{
    for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::NoChildren); *it; ++it) {
        QTreeWidgetItem *item = *it;
        if (item->text(IdColumn) == actionObjectName) {
            return tree->indexFromItem(item, column);
        }
    }
    return {};
}

KKeySequenceWidget *openLocalPrimaryEditor(KShortcutsEditor &editor, const QString &actionObjectName)
{
    auto *tree = editor.findChild<QTreeWidget *>();
    if (!tree) {
        return nullptr;
    }
    const QModelIndex idx = findActionColumnIndex(tree, actionObjectName, LocalPrimaryColumn);
    if (!idx.isValid()) {
        return nullptr;
    }
    Q_EMIT tree->clicked(idx);
    return tree->findChild<KKeySequenceWidget *>();
}

class ConflictDialogResponder
{
public:
    explicit ConflictDialogResponder(bool accept, QString *capturedText = nullptr)
    {
        m_timer.setInterval(10);
        const QDeadlineTimer deadline(5000);
        QObject::connect(&m_timer, &QTimer::timeout, &m_timer, [this, accept, capturedText, deadline]() {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) {
                if (deadline.hasExpired()) {
                    m_timer.stop();
                    QFAIL("Timed out waiting for the conflict dialog");
                }
                return;
            }

            m_timer.stop();
            m_handled = true;

            if (capturedText) {
                QStringList texts;
                const auto labels = dialog->findChildren<QLabel *>();
                for (const QLabel *label : labels) {
                    if (!label->text().isEmpty()) {
                        texts.append(label->text());
                    }
                }
                *capturedText = texts.join(QLatin1Char('\n'));
            }

            if (accept) {
                auto *buttonBox = dialog->findChild<QDialogButtonBox *>();
                if (!buttonBox) {
                    dialog->reject();
                    QFAIL("Conflict dialog has no button box");
                }
                for (QAbstractButton *button : buttonBox->buttons()) {
                    if (buttonBox->buttonRole(button) != QDialogButtonBox::RejectRole) {
                        button->click();
                        return;
                    }
                }
                dialog->reject();
                QFAIL("Conflict dialog has no accept button");
            } else {
                dialog->reject();
            }
        });
        m_timer.start();
    }

    ~ConflictDialogResponder()
    {
        m_timer.stop();
    }

    Q_DISABLE_COPY_MOVE(ConflictDialogResponder)

    bool finish()
    {
        m_timer.stop();
        return m_handled;
    }

private:
    QTimer m_timer;
    bool m_handled = false;
};

struct TwoActionEditorFixture {
    explicit TwoActionEditorFixture(QObject *parent,
                                    const QString &firstId = QStringLiteral("next_tab"),
                                    const QString &firstText = QStringLiteral("Go to Next Tab"),
                                    const QString &secondId = QStringLiteral("other_action"),
                                    const QString &secondText = QStringLiteral("Other Action"))
        : collection(parent)
        , firstAction(collection.addAction(firstId))
        , secondAction(collection.addAction(secondId))
    {
        firstAction->setText(firstText);
        secondAction->setText(secondText);
    }

    static QList<QKeySequence> defaultNextTabShortcuts()
    {
        return {QKeySequence(Qt::CTRL | Qt::Key_PageDown), QKeySequence(Qt::CTRL | Qt::Key_J), QKeySequence(Qt::CTRL | Qt::Key_Tab)};
    }

    std::unique_ptr<KShortcutsEditor> createEditor()
    {
        return std::make_unique<KShortcutsEditor>(&collection, nullptr, KShortcutsEditor::AllActions);
    }

    KActionCollection collection;
    QAction *firstAction;
    QAction *secondAction;
};
}

void tst_KShortcutsEditor::initTestCase()
{
    KLocalizedString::setLanguages({QStringLiteral("en_US")});
}

void tst_KShortcutsEditor::testReassignHiddenThirdShortcut()
{
    TwoActionEditorFixture fixture(this);
    KActionCollection::setDefaultShortcuts(fixture.firstAction, TwoActionEditorFixture::defaultNextTabShortcuts());

    auto editor = fixture.createEditor();
    KKeySequenceWidget *seqWidget = openLocalPrimaryEditor(*editor, QStringLiteral("other_action"));
    QVERIFY(seqWidget != nullptr);

    {
        ConflictDialogResponder responder(true);
        seqWidget->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_Tab), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }

    QCOMPARE(fixture.secondAction->shortcuts(), QList<QKeySequence>{QKeySequence(Qt::CTRL | Qt::Key_Tab)});
    const QList<QKeySequence> expectedNextTab{QKeySequence(Qt::CTRL | Qt::Key_PageDown), QKeySequence(Qt::CTRL | Qt::Key_J)};
    QCOMPARE(fixture.firstAction->shortcuts(), expectedNextTab);
    QVERIFY(editor->isModified());
}

void tst_KShortcutsEditor::testReassignPrimaryKeepsAlternateAndHidden()
{
    TwoActionEditorFixture fixture(this);
    KActionCollection::setDefaultShortcuts(fixture.firstAction, TwoActionEditorFixture::defaultNextTabShortcuts());

    auto editor = fixture.createEditor();
    KKeySequenceWidget *seqWidget = openLocalPrimaryEditor(*editor, QStringLiteral("other_action"));
    QVERIFY(seqWidget != nullptr);

    {
        ConflictDialogResponder responder(true);
        seqWidget->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_PageDown), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }

    const QList<QKeySequence> expectedNextTab{QKeySequence(), QKeySequence(Qt::CTRL | Qt::Key_J), QKeySequence(Qt::CTRL | Qt::Key_Tab)};
    QCOMPARE(fixture.firstAction->shortcuts(), expectedNextTab);
}

void tst_KShortcutsEditor::testReassignHiddenTrimsTrailingEmptySlots()
{
    TwoActionEditorFixture fixture(this);
    fixture.firstAction->setShortcuts({QKeySequence(), QKeySequence(), QKeySequence(Qt::CTRL | Qt::Key_Tab)});

    auto editor = fixture.createEditor();
    KKeySequenceWidget *seqWidget = openLocalPrimaryEditor(*editor, QStringLiteral("other_action"));
    QVERIFY(seqWidget != nullptr);

    {
        ConflictDialogResponder responder(true);
        seqWidget->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_Tab), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }

    QVERIFY(fixture.firstAction->shortcuts().isEmpty());
}

void tst_KShortcutsEditor::testReassignMultiKeyPrefixClearsMultipleSlots()
{
    TwoActionEditorFixture fixture(this, QStringLiteral("multi_action"), QStringLiteral("Multi Action"));
    fixture.firstAction->setShortcuts(
        {QKeySequence(QStringLiteral("Ctrl+X, A")), QKeySequence(Qt::CTRL | Qt::Key_J), QKeySequence(QStringLiteral("Ctrl+X, B"))});

    auto editor = fixture.createEditor();
    KKeySequenceWidget *seqWidget = openLocalPrimaryEditor(*editor, QStringLiteral("other_action"));
    QVERIFY(seqWidget != nullptr);

    {
        ConflictDialogResponder responder(true);
        seqWidget->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_X), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }

    const QList<QKeySequence> expectedMulti{QKeySequence(), QKeySequence(Qt::CTRL | Qt::Key_J)};
    QCOMPARE(fixture.firstAction->shortcuts(), expectedMulti);
    QCOMPARE(fixture.secondAction->shortcuts(), QList<QKeySequence>{QKeySequence(Qt::CTRL | Qt::Key_X)});
}

void tst_KShortcutsEditor::testUndoRestoresStolenHiddenShortcut()
{
    TwoActionEditorFixture fixture(this);
    const QList<QKeySequence> defaults = TwoActionEditorFixture::defaultNextTabShortcuts();
    KActionCollection::setDefaultShortcuts(fixture.firstAction, defaults);

    auto editor = fixture.createEditor();
    KKeySequenceWidget *seqWidget = openLocalPrimaryEditor(*editor, QStringLiteral("other_action"));
    QVERIFY(seqWidget != nullptr);

    {
        ConflictDialogResponder responder(true);
        seqWidget->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_Tab), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }

    editor->undo();
    QCOMPARE(fixture.firstAction->shortcuts(), defaults);
    QVERIFY(fixture.secondAction->shortcuts().isEmpty());
    QVERIFY(!editor->isModified());
}

void tst_KShortcutsEditor::testCancelConflictDialogLeavesShortcutsUntouched()
{
    TwoActionEditorFixture fixture(this);
    const QList<QKeySequence> defaults = TwoActionEditorFixture::defaultNextTabShortcuts();
    KActionCollection::setDefaultShortcuts(fixture.firstAction, defaults);

    auto editor = fixture.createEditor();
    KKeySequenceWidget *seqWidget = openLocalPrimaryEditor(*editor, QStringLiteral("other_action"));
    QVERIFY(seqWidget != nullptr);

    {
        ConflictDialogResponder responder(false);
        seqWidget->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_Tab), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }

    QCOMPARE(fixture.firstAction->shortcuts(), defaults);
    QVERIFY(fixture.secondAction->shortcuts().isEmpty());
    QVERIFY(!editor->isModified());
}

void tst_KShortcutsEditor::testConflictDialogShowsActualConflictingShortcut()
{
    KActionCollection collection(this);
    QAction *nextTab = collection.addAction(QStringLiteral("next_tab"));
    nextTab->setText(QStringLiteral("Go to Next Tab"));
    KActionCollection::setDefaultShortcuts(
        nextTab,
        {QKeySequence(Qt::CTRL | Qt::Key_PageDown), QKeySequence(Qt::CTRL | Qt::Key_J), QKeySequence(Qt::CTRL | Qt::Key_Tab)});

    QAction *multi = collection.addAction(QStringLiteral("multi_action"));
    multi->setText(QStringLiteral("Multi Action"));
    multi->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_1), QKeySequence(QStringLiteral("Ctrl+X, A")), QKeySequence(QStringLiteral("Ctrl+X, B"))});

    KKeySequenceWidget widget;
    widget.setCheckActionCollections({&collection});

    // Conflict with 3rd (hidden) shortcut
    QString dialogText;
    {
        ConflictDialogResponder responder(false, &dialogText);
        widget.setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_Tab), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }
    const QString tabText = QKeySequence(Qt::CTRL | Qt::Key_Tab).toString(QKeySequence::NativeText);
    const QString pgDownText = QKeySequence(Qt::CTRL | Qt::Key_PageDown).toString(QKeySequence::NativeText);
    QVERIFY2(dialogText.contains(QStringLiteral("'%1'").arg(tabText)), qPrintable(dialogText));
    QVERIFY2(!dialogText.contains(QStringLiteral("'%1'").arg(pgDownText)), qPrintable(dialogText));

    // Conflict with 2nd (alternate) shortcut
    dialogText.clear();
    {
        ConflictDialogResponder responder(false, &dialogText);
        widget.setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_J), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }
    const QString jText = QKeySequence(Qt::CTRL | Qt::Key_J).toString(QKeySequence::NativeText);
    QVERIFY2(dialogText.contains(QStringLiteral("'%1'").arg(jText)), qPrintable(dialogText));
    QVERIFY2(!dialogText.contains(QStringLiteral("'%1'").arg(pgDownText)), qPrintable(dialogText));

    // Multi-key prefix conflicting with both slot 1 and slot 2
    dialogText.clear();
    {
        ConflictDialogResponder responder(false, &dialogText);
        widget.setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_X), KKeySequenceWidget::Validate);
        QVERIFY(responder.finish());
    }
    const QString xaText = QKeySequence(QStringLiteral("Ctrl+X, A")).toString(QKeySequence::NativeText);
    const QString xbText = QKeySequence(QStringLiteral("Ctrl+X, B")).toString(QKeySequence::NativeText);
    const QString oneText = QKeySequence(Qt::CTRL | Qt::Key_1).toString(QKeySequence::NativeText);
    QVERIFY2(dialogText.contains(xaText), qPrintable(dialogText));
    QVERIFY2(dialogText.contains(xbText), qPrintable(dialogText));
    QVERIFY2(!dialogText.contains(QStringLiteral("'%1'").arg(oneText)), qPrintable(dialogText));
}

void tst_KShortcutsEditor::testAllDefaultRestoresHiddenAndRemovesExtraShortcuts()
{
    TwoActionEditorFixture fixture(this,
                                   QStringLiteral("next_tab"),
                                   QStringLiteral("Go to Next Tab"),
                                   QStringLiteral("extra_action"),
                                   QStringLiteral("Extra Action"));
    const QList<QKeySequence> threeDefaults = TwoActionEditorFixture::defaultNextTabShortcuts();
    KActionCollection::setDefaultShortcuts(fixture.firstAction, threeDefaults);
    // Simulate only the hidden 3rd shortcut having been removed
    fixture.firstAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_PageDown), QKeySequence(Qt::CTRL | Qt::Key_J)});

    const QList<QKeySequence> twoDefaults{QKeySequence(Qt::CTRL | Qt::Key_1), QKeySequence(Qt::CTRL | Qt::Key_2)};
    KActionCollection::setDefaultShortcuts(fixture.secondAction, twoDefaults);
    // Simulate an extra 3rd shortcut having been set
    fixture.secondAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_1), QKeySequence(Qt::CTRL | Qt::Key_2), QKeySequence(Qt::CTRL | Qt::Key_3)});

    auto editor = fixture.createEditor();
    editor->allDefault();

    QCOMPARE(fixture.firstAction->shortcuts(), threeDefaults);
    QCOMPARE(fixture.secondAction->shortcuts(), twoDefaults);
    QVERIFY(editor->isModified());

    // Undo should revert allDefault()
    editor->undo();
    QCOMPARE(fixture.firstAction->shortcuts(), (QList<QKeySequence>{QKeySequence(Qt::CTRL | Qt::Key_PageDown), QKeySequence(Qt::CTRL | Qt::Key_J)}));
    QCOMPARE(fixture.secondAction->shortcuts(),
             (QList<QKeySequence>{QKeySequence(Qt::CTRL | Qt::Key_1), QKeySequence(Qt::CTRL | Qt::Key_2), QKeySequence(Qt::CTRL | Qt::Key_3)}));
    QVERIFY(!editor->isModified());
}

QTEST_MAIN(tst_KShortcutsEditor)
#include "kshortcutseditor_unittest.moc"
