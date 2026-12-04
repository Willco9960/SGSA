import serial
import time
import binascii


# Calculate the same CRC used by the STM32
def calculate_crc16(message):
    return binascii.crc_hqx(message.encode("ascii"), 0xFFFF)


# Open the Jetson UART using the same settings as the STM32
ser = serial.Serial(
    port='/dev/ttyTHS1',
    baudrate=115200,
    bytesize=serial.EIGHTBITS,
    parity=serial.PARITY_NONE,
    stopbits=serial.STOPBITS_ONE,
    timeout=1
)

print("Jetson listening on /dev/ttyTHS1 ...")
print("Reset the STM32 to start the test.")

# Keep a partial line if it arrives across multiple reads
received_bytes = bytearray()

# Track the sequence numbers that pass the CRC check
received_sequences = set()
invalid_messages = 0

try:
    while True:
        if ser.in_waiting > 0:

            # Add available bytes to the buffer
            received_bytes.extend(ser.read(ser.in_waiting))

            # Process each complete line ending in a newline
            while b'\n' in received_bytes:
                line, _, remaining = received_bytes.partition(b'\n')
                received_bytes = bytearray(remaining)

                try:
                    data = line.decode("ascii")
                except UnicodeDecodeError:
                    invalid_messages += 1
                    print("Invalid message: non-ASCII data")
                    continue

                # The STM32 sends this summary after 100 attempts
                if data.startswith("RESULT,"):
                    print("\nSTM32 summary:", data)
                    print("Valid unique messages:", len(received_sequences))
                    print("Invalid messages:", invalid_messages)
                    continue

                # Separate the message from its transmitted CRC
                try:
                    payload, crc_text = data.split("*")
                    received_crc = int(crc_text, 16)

                    # DATA messages have five comma-separated fields
                    fields = payload.split(",")
                    if len(fields) != 5 or fields[0] != "DATA":
                        raise ValueError

                    sequence = int(fields[1])
                    if not 1 <= sequence <= 100:
                        raise ValueError

                except ValueError:
                    invalid_messages += 1
                    print("Invalid message format:", data)
                    continue

                # Check the CRC before acknowledging the message
                calculated_crc = calculate_crc16(payload)

                if received_crc != calculated_crc:
                    invalid_messages += 1
                    print("CRC mismatch:", data)
                    continue

                received_sequences.add(sequence)

                # The STM32 sends 1 when the latest DHT11 reading is valid.
                sensor_valid = fields[2]
                temperature = fields[3]
                humidity = fields[4]

                if sensor_valid == "1":
                    print(
                        f"Message {sequence:03d} | "
                        f"Temperature: {temperature} °C | "
                        f"Humidity: {humidity}%"
                    )
                else:
                    print(f"Message {sequence:03d} | Sensor reading unavailable")

                # Send an ACK with the same sequence number
                ack_payload = f"ACK,{sequence:03d}"
                ack_crc = calculate_crc16(ack_payload)
                ack_message = f"{ack_payload}*{ack_crc:04X}\n"

                ser.write(ack_message.encode("ascii"))

        time.sleep(0.01)

except KeyboardInterrupt:
    print("Closing...")

finally:
    # Close the UART when the program stops
    ser.close()