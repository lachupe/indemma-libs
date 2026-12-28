// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ChunkFrame.h"

#include <utility>

MudChunk classifyMudChunk(const bool goAhead,
                          const bool backspace,
                          const QString &plain,
                          const bool speech)
{
    MudChunk chunk;
    chunk.plain = plain;
    if (backspace) {
        chunk.kind = MudChunkKindEnum::TWIDDLER;
        return chunk;
    }
    if (goAhead) {
        chunk.pager = parsePagerLine(plain);
        chunk.kind = chunk.pager.has_value() ? MudChunkKindEnum::PAGER : MudChunkKindEnum::PROMPT;
        return chunk;
    }
    chunk.kind = MudChunkKindEnum::LINE;
    if (speech) {
        return chunk;
    }
    qsizetype length = 0;
    if (std::optional<PagerLine> pager = matchPager(plain, length)) {
        if (stripPagerPrefix(chunk.plain)) {
            chunk.pager = std::move(pager);
        }
    }
    return chunk;
}

ChunkFrameListener::~ChunkFrameListener() = default;

ChunkFrame::ChunkFrame(ChunkFrameListener &listener)
    : m_listener{listener}
{}

bool ChunkFrame::takesPagerAnswer()
{
    return std::exchange(m_pagerOpen, false);
}

MudChunk ChunkFrame::begin(const bool goAhead,
                           const bool backspace,
                           const QString &plain,
                           const bool speech)
{
    MudChunk chunk = classifyMudChunk(goAhead, backspace, plain, speech);
    m_chunk = chunk.kind;
    m_quietEnded = false;
    hideQuietChunk(chunk);
    if (chunk.pager.has_value()) {
        // A pager glued to a line was answered before the line came.
        m_pagerOpen = chunk.kind == MudChunkKindEnum::PAGER;
        m_listener.onPager(*chunk.pager);
    } else if (chunk.kind == MudChunkKindEnum::PROMPT) {
        m_pagerOpen = false;
    }
    return chunk;
}

void ChunkFrame::hideQuietChunk(MudChunk &chunk)
{
    if (chunk.pager.has_value()) {
        chunk.pager->hidden = m_quiet.receivePager(*chunk.pager).hidden;
        chunk.hidden = chunk.pager->hidden && chunk.kind == MudChunkKindEnum::PAGER;
    } else if (chunk.kind == MudChunkKindEnum::PROMPT) {
        const QuietCapture::Verdict verdict = m_quiet.receivePrompt();
        chunk.hidden = verdict.hidden;
        m_quietEnded = verdict.ended;
    }
    chunk.held = (m_quiet.isOpen()
                  && (chunk.kind == MudChunkKindEnum::LINE
                      || chunk.kind == MudChunkKindEnum::TWIDDLER))
                 || (chunk.kind == MudChunkKindEnum::LINE && m_quiet.claims(chunk.plain));
}

void ChunkFrame::end()
{
    const bool prompt = std::exchange(m_chunk, MudChunkKindEnum::LINE) == MudChunkKindEnum::PROMPT;
    // After every reader's package of this prompt, so that whoever asked finds them published;
    // and before onRealPrompt, at which the runner judges.
    if (std::exchange(m_quietEnded, false)) {
        m_listener.onQuietEnded();
    }
    if (prompt) {
        m_listener.onRealPrompt();
    }
}

void ChunkFrame::reset()
{
    m_chunk = MudChunkKindEnum::LINE;
    m_pagerOpen = false;
    m_quiet.reset();
    m_quiet.forgetRun();
    m_quietEnded = false;
}
