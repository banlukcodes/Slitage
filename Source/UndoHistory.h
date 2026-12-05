#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <deque>
#include <vector>

namespace slitage
{
/** Undo/redo of parameter changes made in the editor.

    Unlike an UndoManager on the parameter tree, this only records what the user
    does with the mouse (host automation never ends up in the history). The editor
    calls beginEdit() on every mouse-down and poll() from its timer; a change is
    committed once the mouse is released and the values differ.

    An edit is undone to the values of the last poll() before it began: a switch
    changes its parameter in its own mouse-down, before the editor's listener for
    that click calls beginEdit(). */
class UndoHistory
{
public:
    explicit UndoHistory (juce::AudioProcessor& p) : processor (p) {}

    using Snapshot = std::vector<float>;

    void beginEdit()
    {
        if (! pending)
        {
            if (before.empty())
                before = capture();

            pending = true;
        }

        idleTicks = 0;
    }

    /** Call regularly (e.g. 60 Hz) from the message thread. */
    void poll (bool mouseIsDown)
    {
        if (! pending)
        {
            before = capture();   // what an edit that begins now is undone to
            return;
        }

        if (mouseIsDown)
            return;

        auto now = capture();

        if (now != before)
        {
            push (before, now);
            before = std::move (now);
            pending = false;
        }
        else if (++idleTicks > 600)   // ~10 s: e.g. a menu that was opened and closed again
        {
            pending = false;
        }
    }

    bool canUndo() const noexcept   { return ! undoStack.empty() || pendingHasChanges(); }
    bool canRedo() const noexcept   { return ! redoStack.empty(); }

    void undo()
    {
        poll (false);

        if (undoStack.empty())
            return;

        auto entry = undoStack.back();
        undoStack.pop_back();
        apply (entry.before);
        redoStack.push_back (std::move (entry));
    }

    void redo()
    {
        if (redoStack.empty())
            return;

        auto entry = redoStack.back();
        redoStack.pop_back();
        apply (entry.after);
        undoStack.push_back (std::move (entry));
    }

private:
    struct Entry { Snapshot before, after; };

    static bool isRecorded (juce::AudioProcessorParameter* p)
    {
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            return rp->getParameterID() != "bypass";

        return false;
    }

    Snapshot capture() const
    {
        Snapshot s;
        s.reserve ((size_t) processor.getParameters().size());

        for (auto* p : processor.getParameters())
            s.push_back (isRecorded (p) ? p->getValue() : 0.0f);

        return s;
    }

    bool pendingHasChanges() const    { return pending && capture() != before; }

    void push (Snapshot b, Snapshot a)
    {
        undoStack.push_back ({ std::move (b), std::move (a) });

        while (undoStack.size() > 200)
            undoStack.pop_front();

        redoStack.clear();
    }

    void apply (const Snapshot& s)
    {
        const auto& ps = processor.getParameters();

        for (int i = 0; i < ps.size() && (size_t) i < s.size(); ++i)
        {
            auto* p = ps[i];

            if (isRecorded (p) && std::abs (p->getValue() - s[(size_t) i]) > 1.0e-7f)
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (s[(size_t) i]);
                p->endChangeGesture();
            }
        }

        before = capture();
    }

    juce::AudioProcessor& processor;
    std::deque<Entry> undoStack, redoStack;
    Snapshot before;
    bool pending = false;
    int idleTicks = 0;
};
} // namespace slitage
