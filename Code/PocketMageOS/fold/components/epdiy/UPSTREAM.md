This snapshot comes from vroland/epdiy at 42c16127dc5d4bca15e830624f22666ad914575f with the working GPIO46 board and ED060KD1 panel definitions. The LCD split-frame DMA path follows the local ed060kd1_serial example, including alternating descriptor lists, four bounce buffers and verification of late terminal EOF. The included LICENSE applies to this component.

Fold's monochrome transition encoding, A2 timing profile and masked INIT recovery are in fold/board. The application selects its waveform on each draw.
