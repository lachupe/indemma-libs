#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineReader.h"
#include "QuietCapture.h"
#include "TradeLines.h"
#include "support/macros.h"

#include <cstdint>
#include <optional>
#include <utility>

#include <QString>

/// Where ChunkFrame sends what it finds: in MMapper, the game observer (sig2_pager,
/// sig2_quietEnded, sig2_realPrompt).
class NODISCARD ChunkFrameListener
{
public:
    virtual ~ChunkFrameListener();
    /// A pager line, a whole chunk or glued to a line's front.
    virtual void onPager(const PagerLine &pager) = 0;
    /// The prompt that closed a quiet command's window, after every reader had it.
    virtual void onQuietEnded() = 0;
    /// A real prompt (not the pager), after every reader had it.
    virtual void onRealPrompt() = 0;
};

/// What MumeXmlParser does with one chunk of MUME's output.
enum class NODISCARD MudChunkKindEnum : uint8_t {
    /// A line ending in a newline.
    LINE,
    /// A chunk on a GA that is the pager line: not a prompt.
    PAGER,
    /// A chunk on a GA that is not the pager: the real prompt.
    PROMPT,
    /// A turn of the spinner (backspaces), neither.
    TWIDDLER
};

struct NODISCARD MudChunk final
{
    MudChunkKindEnum kind = MudChunkKindEnum::LINE;
    /// PAGER, and a LINE that had a pager glued to its front.
    std::optional<PagerLine> pager;
    /// The plain text the line readers get: a glued pager taken off.
    QString plain;
    /// The chunk is of a quiet command's reply and must not be sent to the terminal
    /// (QuietCapture). Every reader still reads it.
    bool hidden = false;
    bool held = false;
};

/// Decides once what a chunk is, so that every reader agrees: `goAhead` and `backspace` are
/// how the telnet filter framed it, `plain` its text with colour removed.
NODISCARD MudChunk classifyMudChunk(bool goAhead,
                                    bool backspace,
                                    const QString &plain,
                                    bool speech = false);

/// The frame MumeXmlParser puts round each chunk of MUME's output, owned by it: what the chunk is
/// (a line, the pager, the real prompt or a twiddler), the pager's state, the window of a quiet
/// command (QuietCapture), and the promise that at a real prompt every reader's package goes out
/// before onRealPrompt.
///
/// MumeXmlParser calls begin() first for every chunk, hands the chunk to its readers, and calls
/// end() last, after everything else it publishes for that chunk; end() of a real prompt emits
/// onQuietEnded when the prompt closed a quiet command's window, then onRealPrompt. A pager
/// chunk calls onPager and nothing else, and does not count as a prompt for any reader.
class NODISCARD ChunkFrame final : public LineReader
{
private:
    ChunkFrameListener &m_listener;
    MudChunkKindEnum m_chunk = MudChunkKindEnum::LINE;
    bool m_pagerOpen = false;
    QuietCapture m_quiet;
    /// The chunk being read is the prompt that closed the quiet command's window.
    bool m_quietEnded = false;

public:
    explicit ChunkFrame(ChunkFrameListener &listener);

    /// A line on its way to MUME. True when it is the answer to a pager ("", "q", "b", ...),
    /// whoever sent it, which must not count as a command for any reader.
    NODISCARD bool takesPagerAnswer();
    NODISCARD MudChunk begin(bool goAhead,
                             bool backspace,
                             const QString &plain,
                             bool speech = false);
    void hold(const QString &plain, QuietTrafficEnum traffic, QuietCapture::Release release)
    {
        m_quiet.hold(plain, traffic, std::move(release));
    }
    void hold(const MudChunk &chunk, QuietTrafficEnum traffic, QuietCapture::Release release)
    {
        const bool twiddler = chunk.kind == MudChunkKindEnum::TWIDDLER;
        hold(chunk.plain, twiddler ? QuietTrafficEnum::OTHER : traffic, std::move(release));
    }
    void holdExits(QuietCapture::Release release) { m_quiet.holdExits(std::move(release)); }
    void noteQuietMoved() { m_quiet.noteMoved(); }
    void noteQuietRoom() { m_quiet.noteRoom(); }
    /// After everything else for the chunk: onQuietEnded, and onRealPrompt for a real prompt.
    void end();
    /// Whether the last chunk from MUME left a pager waiting for its answer.
    NODISCARD bool pagerOpen() const { return m_pagerOpen; }

    NODISCARD ResetSet resetsOn() const override
    {
        return {ResetReason::DISCONNECTED, ResetReason::ECHO_OFF, ResetReason::XML_LOST};
    }
    void reset() override;

    void receiveQuietCommand(QuietCommandEnum what, const QString &line)
    {
        m_quiet.receiveCommand(what, line);
    }
    NODISCARD bool quietOpen() const { return m_quiet.isOpen(); }
    void setSentMarks(QuietCapture::SentMarks fn) { m_quiet.setSentMarks(std::move(fn)); }

private:
    void hideQuietChunk(MudChunk &chunk);
};
