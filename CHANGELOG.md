# Changelog

## 1.0.5 (2026-12-24)

- The editor no longer says "Not applied" while your curve is active. For a curve applied with an older version it can say so once more, until the next logon or Apply
- Every logon applies exactly the same undervolt as the last Apply

## 1.0.4 (2026-12-22)

- ultraUnderVolt also updates itself at logon, after it has applied the curve. The new version is used from the next start

## 1.0.3 (2026-12-22)

- A curve is only skipped at logon after a real crash: a blue screen, an unexpected restart or a graphics driver that stopped responding. Smaller driver errors, like those a single game can cause, no longer count

## 1.0.2 (2026-12-21)

- "Apply at logon" is on from the first start; switched off, it stays off

## 1.0.1 (2026-12-21)

- The messages at logon are sharp on scaled screens

## 1.0.0 (2026-12-21)

- First release: a one-handle undervolt editor for NVIDIA RTX cards, with "Quiet" presets, Apply at logon, and a crash check that keeps a curve that may have crashed the card from being applied again
- ultraUnderVolt keeps itself up to date: once a day while the editor is open it checks GitHub for a new release and installs it for the next start
