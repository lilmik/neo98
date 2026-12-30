// SPDX-License-Identifier: GPL-2.0-or-later
// Timed Sleep includes PaceFrame and WaitForVerticalBlank. Read the same
// clock as Runnable() and respect deadlines even during the short poll.
unsigned Application::IdleWaitMicroseconds(unsigned limit)
{
    if (!limit) return 0;
    const auto start = Now();
    constexpr unsigned ShortPoll = 6000;
    unsigned wait = limit;
    auto shortPoll = [&] { if (wait > ShortPoll) wait = ShortPoll; };
    auto due = [&](unsigned long long deadline) {
        // An already due but non-runnable timer may be waiting for a message
        // filter or a blocked owner. Poll it without spinning.
        if (deadline <= start) shortPoll();
        else if (deadline - start < wait) wait = unsigned(deadline - start);
    };
    auto live = [&](const auto &c) {
        return c.used && !c.done && c.app && c.app != this;
    };
    // A timer in a child can signal an object that a different process is
    // waiting for. Service due kernel timers before testing any thread.
    if (timers_armed) TickWaitableTimers();
    for (const auto &c : children)
        if (live(c) && c.app->timers_armed) c.app->TickWaitableTimers();
    if (SystemRunnable()) return 0;
    if (wait > ShortPoll && (HasNetworkSockets() || User::FrameTrackActive() || JournalAny())) shortPoll();
    auto check = [&](const Application &task) {
        if (task.dos_vm || task.hold_starter_thread) shortPoll();
        if (task.hold_starter_thread) due(task.hold_starter_until);
        if (task.timers_armed)
        {
            if (task.timers_next_due) due(task.timers_next_due);
            else
            {
                // The cache is zero when absolute timers are armed. Those
                // need a short poll, but relative timers can still be nearer.
                shortPoll();
                for (const auto &event : events)
                    if (event.references && event.timer && event.active && !event.absolute &&
                        event.timer_owner == &task) due(event.due);
            }
        }
        for (const auto &timer : task.timers)
            if (timer.used && !timer.pending) due(timer.deadline);
        for (unsigned i = 0, count = task.ThreadSlotLimit(); i < count; ++i)
        {
            const auto &t = task.threads[i];
            if (!t.fiber || t.done || t.suspended) continue;
            if (t.deadline) due(t.deadline);
            // Message/input and kernel object waits are woken by the host
            // input queue or the guest itself. Other waits can depend on
            // external or untracked events, so retain the short poll.
            if (t.block != 1 && t.block != 2 && t.block != 3 && t.block != 7) shortPoll();
        }
    };
    check(*this);
    for (const auto &c : children)
        if (live(c)) check(*c.app);
    const auto elapsed = Now() - start;
    return elapsed < wait ? unsigned(wait - elapsed) : 0;
}
