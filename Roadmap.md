# Bela Roadmap.


## Current tasks
1. Ensure that our new overlay ('./control_board/overlays/') follows the same approach as the BELA-CTAG overlay (for SPI) and does not conflict with the base BELA overlay.
2. Disable/remove the existing Bela IDE service.
3. Look at ways to simplify the audio processing model by
   1. Separating the audio engine into a completely separate binary that communicates with the UI application via AF_UNIX sockets. (Server)
   2. Have a separate socket client that acts as a webserver, runs the GUI (yet to be developed).
4. Test GUI functionality.
5. Finish electrical design of breakout cape.
6. Do mechanical design for output.

## Reference material:
- https://www.waveshare.com/3.5inch-Capacitive-Touch-LCD.htm
- Bela Overlay: wsl:/mnt/bela/lib/firmware/BB-BELA-00A1.dtbo
- Bela SPI example: /mnt/bela/lib/firmware/BB-BELA-CTAG-SPI-00A0.dtbo




