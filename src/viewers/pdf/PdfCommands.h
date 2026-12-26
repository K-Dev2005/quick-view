#pragma once

#include "viewers/pdf/PdfTypes.h"

#include <QUndoCommand>
#include <QVector>
#include <functional>

namespace QuickView::Pdf {

class AddAnnotationCommand final : public QUndoCommand {
public:
    using AddFn = std::function<void(const PdfAnnotation&)>;
    using RemoveFn = std::function<void(int annotationId)>;

    AddAnnotationCommand(
        PdfAnnotation annot,
        AddFn addFn,
        RemoveFn removeFn,
        QUndoCommand* parent = nullptr
    )
        : QUndoCommand(labelForType(annot.type), parent)
        , m_annot(std::move(annot))
        , m_add(std::move(addFn))
        , m_remove(std::move(removeFn)) {}

    void redo() override { m_add(m_annot); }
    void undo() override { m_remove(m_annot.id); }

private:
    static QString labelForType(AnnotationType type) {
        switch (type) {
        case AnnotationType::Highlight: return QObject::tr("Highlight");
        case AnnotationType::TextNote:  return QObject::tr("Add Note");
        case AnnotationType::Signature: return QObject::tr("Add Signature");
        }
        return QObject::tr("Add Annotation");
    }

    PdfAnnotation m_annot;
    AddFn m_add;
    RemoveFn m_remove;
};

class RemoveAnnotationCommand final : public QUndoCommand {
public:
    using AddFn = std::function<void(const PdfAnnotation&)>;
    using RemoveFn = std::function<void(int annotationId)>;

    RemoveAnnotationCommand(
        PdfAnnotation annot,
        AddFn addFn,
        RemoveFn removeFn,
        QUndoCommand* parent = nullptr
    )
        : QUndoCommand(QObject::tr("Delete Annotation"), parent)
        , m_annot(std::move(annot))
        , m_add(std::move(addFn))
        , m_remove(std::move(removeFn)) {}

    void redo() override { m_remove(m_annot.id); }
    void undo() override { m_add(m_annot); }

private:
    PdfAnnotation m_annot;
    AddFn m_add;
    RemoveFn m_remove;
};

class UpdateAnnotationCommand final : public QUndoCommand {
public:
    using ReplaceFn = std::function<void(const PdfAnnotation&)>;

    UpdateAnnotationCommand(
        PdfAnnotation before,
        PdfAnnotation after,
        QString label,
        ReplaceFn replaceFn,
        QUndoCommand* parent = nullptr
    )
        : QUndoCommand(std::move(label), parent)
        , m_before(std::move(before))
        , m_after(std::move(after))
        , m_replace(std::move(replaceFn)) {}

    void redo() override { m_replace(m_after); }
    void undo() override { m_replace(m_before); }

private:
    PdfAnnotation m_before;
    PdfAnnotation m_after;
    ReplaceFn m_replace;
};

class ReorderPageCommand final : public QUndoCommand {
public:
    using MoveFn = std::function<void(int fromIndex, int toIndex)>;

    ReorderPageCommand(int fromIndex, int toIndex, MoveFn moveFn, QUndoCommand* parent = nullptr)
        : QUndoCommand(QObject::tr("Reorder Page"), parent)
        , m_from(fromIndex)
        , m_to(toIndex)
        , m_move(std::move(moveFn)) {}

    void redo() override { m_move(m_from, m_to); }
    void undo() override { m_move(m_to, m_from); }

private:
    int m_from = 0;
    int m_to = 0;
    MoveFn m_move;
};

class DeletePageCommand final : public QUndoCommand {
public:
    using InsertFn = std::function<void(int index, const QVector<PageSlot>& pageSlots)>;
    using RemoveFn = std::function<void(int index, int count)>;

    DeletePageCommand(int index, PageSlot slot, InsertFn insertFn, RemoveFn removeFn, QUndoCommand* parent = nullptr)
        : QUndoCommand(QObject::tr("Delete Page"), parent)
        , m_index(index)
        , m_slot(std::move(slot))
        , m_insert(std::move(insertFn))
        , m_remove(std::move(removeFn)) {}

    void redo() override { m_remove(m_index, 1); }
    void undo() override { m_insert(m_index, {m_slot}); }

private:
    int m_index = 0;
    PageSlot m_slot;
    InsertFn m_insert;
    RemoveFn m_remove;
};

class MergePagesCommand final : public QUndoCommand {
public:
    using InsertFn = std::function<void(int index, const QVector<PageSlot>& pageSlots)>;
    using RemoveFn = std::function<void(int index, int count)>;

    MergePagesCommand(int insertIndex, QVector<PageSlot> newSlots, InsertFn insertFn, RemoveFn removeFn, QUndoCommand* parent = nullptr)
        : QUndoCommand(QObject::tr("Merge PDF Pages"), parent)
        , m_insertIndex(insertIndex)
        , m_slots(std::move(newSlots))
        , m_insert(std::move(insertFn))
        , m_remove(std::move(removeFn)) {}

    void redo() override { m_insert(m_insertIndex, m_slots); }
    void undo() override { m_remove(m_insertIndex, static_cast<int>(m_slots.size())); }

private:
    int m_insertIndex = 0;
    QVector<PageSlot> m_slots;
    InsertFn m_insert;
    RemoveFn m_remove;
};

} // namespace QuickView::Pdf
