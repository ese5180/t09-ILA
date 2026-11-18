# Microphone power acceptance test

Compare continuous RX with duty-cycled RX on the same XIAO. Use the same supply voltage, wiring, logging and sound sequence for both images. After boot stabilization, record three 60-second PPK2 traces per image. Pass when each paired optimized run has lower mean current and the optimized image repeatedly resumes delivering changing PCM statistics without capture errors for at least 60 seconds. Report the magnitude and variability of savings. Brief sounds during the one-second off interval can be missed.

Save time-aligned current traces and compute mean current in mA, energy in mJ (mean mA × supply V × duration s), and percent reduction (100 × (baseline mean − optimized mean) / baseline mean). Confirm the power path with the TA before energizing the board.
