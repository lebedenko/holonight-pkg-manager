# Actionable post-update reports

The transaction result and the in-memory Last update report share a card and the same advisor snapshot.
A successful system upgrade displays the number of changes returned by the helper and starts with its
package list collapsed. Failure results keep the changed list open. The report's detection details and
the package disclosure are independent. The dialogs scroll above a fixed Close control.

The pure advisor emits service targets from U1, newly failed units from P3, and PID, start time, name and
replaced path from P4. It retains the original findings and evidence. The existing post-report worker
looks up only these PIDs with systemd's read-only `GetUnitByPID` and unit properties, with service activation
disabled and a one-second shared deadline. The process must still belong to the current user and have
the recorded start time on both sides of the lookup. The user manager is queried first. The system
manager's per-user manager service is excluded as a restart target.

User-manager application units and aliases are matched against launchable desktop entries by their XDG
desktop file IDs. The highest-priority XDG directory supplying an ID wins, including when its entry is hidden.
The resolver filters the winning entries for launchability before requiring exactly one match. It then resolves
the name using the effective `LC_MESSAGES` locale, trying country and modifier, country alone, modifier alone,
language alone, and the unlocalized name. Missing or ambiguous identities,
unavailable managers, and vanished processes keep their PID and replaced file in detection details.
See [systemd desktop integration](https://systemd.io/DESKTOP_ENVIRONMENTS/) and the
[Desktop Entry Specification](https://specifications.freedesktop.org/desktop-entry/latest/).

The card shows failed-unit status guidance before routine restarts and keeps the highest-level finding
in the summary. Restart commands are keyed by manager and canonical unit, validated as literal service
names, and available for clipboard copying. Reboot, logout, and service or application restarts remain
user actions.

Focused advisor, fake bus and runtime tests exercise target detection and deduplication, ownership races,
the lookup deadline, desktop identity, disclosure behavior, and reports in a constrained window.
