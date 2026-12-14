# Bike360 first-build budget

Prepared November 2, 2026. Budget currency CAD, assuming Ontario delivery and 13% HST. USD conversion uses a conservative planning multiplier of 1.45 CAD/USD, not a quoted exchange rate. Listed prices are page/search observations, not checkout quotes. No purchases made.

| Item | CAD allocation | Basis |
|---|---:|---|
| Waveshare D500 kit | 140.00 | US$95.99 x 1.45 = $139.19, rounded up |
| Raspberry Pi 4B 2GB | 96.25 | PiShop listed CAD price |
| IMU board | 43.00 | Adafruit BNO085 US$29.50 x 1.45 = $42.78; integration still to validate |
| 32GB microSD | 28.95 | PiShop official card listed CAD price; reuse saves this |
| Battery + suitable power cable | 35.00 | Allowance, no verified product selected; bench load test required |
| UART wiring / interface allowance | 15.00 | Allowance; kit bridge availability and QNX support unverified |
| Basic mount, fasteners, case | 20.00 | Allowance, reuse existing backpack |
| Existing phone for video | 0.00 | Assumes already owned; manual sync initially |
| Subtotal | 378.20 | |
| Shipping reserve | 30.00 | Estimate across suppliers, not guaranteed |
| HST reserve | 53.07 | 13% of subtotal + shipping |
| Contingency | 35.00 | FX spread, duty/brokerage or small missing parts |
| Planned total | **496.27** | **Only $3.73 below $500 cap** |

This is a tight ceiling, not a firm delivered quote. For a safer first order defer the IMU: estimated delivered total with the same reserves is $447.68. That buys a stationary/level-mount lidar prototype, not a validated wearable motion-compensated system. Reusing a microSD saves a further $32.71 including assumed tax. If checkout exceeds cap, reuse/omit hardware before purchasing; do not consume contingency twice.

No radar, new camera, GPS module, custom PCB, premium enclosure, tools or new backpack in this budget. Existing laptop, phone, backpack and basic tools are assumed. QNX license eligibility and any required target packages must be confirmed before ordering. Do not substitute a presence-only radar later: approaching-object measurement requires suitable range/velocity outputs.

## Sources

- D500 kit, US$95.99, nominal 6–13Hz (10Hz typical), UART 230400, 5V supply: https://www.waveshare.com/product/d500-lidar-kit.htm
- Pi 4B 2GB, CAD $96.25: https://www.pishop.ca/product-category/raspberry-pi/raspberry-pi-boards/current-pi-boards/?sort=alphaasc
- BNO085, US$29.50: https://www.adafruit.com/product/4754?media_type=image
- Official 32GB microSD, CAD $28.95: https://www.pishop.ca/product/raspberry-pi-sd-card-32gb/

## Purchase sequence

1. Run replay for $0. Confirm QNX target image and exact serial integration plan.
2. Order only Pi + lidar + storage and bench power as needed. Use a fixed mount to validate real returns.
3. Add IMU and wearable mount after verifying field of view and measured distance stability. Confirm IMU bus support and driver effort before selecting BNO085 definitively.
4. Radar and camera automation are separate later-budget decisions.
