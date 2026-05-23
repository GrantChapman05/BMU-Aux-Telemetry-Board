import os
import re
import sys

try:
    import openpyxl
except ImportError:
    print("FAIL: 'openpyxl' module not found. Run 'pip install openpyxl' before executing.")
    sys.exit(1)

def parse_trc_to_xlsx(target_excel="LOBF-Temp-Decode.xlsx"):
    # Regex designed to strictly match PCAN-View TRC lines for IDs 181F to 1825
    regex = re.compile(
        r"\s*\d+\)\s+[\d\.]+\s+Rx\s+(18(?:1F|20|21|22|23|24|25)C8[0-9A-F]{2})\s+8\s+"
        r"([0-9A-F]{2}\s[0-9A-F]{2})\s+"
        r"([0-9A-F]{2}\s[0-9A-F]{2})\s+"
        r"([0-9A-F]{2}\s[0-9A-F]{2})\s+"
        r"([0-9A-F]{2}\s[0-9A-F]{2})",
        re.IGNORECASE
    )

    trc_files = [f for f in os.listdir('.') if f.lower().endswith('.trc')]
    
    if not trc_files:
        print("FAIL: No .trc files found in the current directory.")
        return

    if not os.path.exists(target_excel):
        print(f"FAIL: Target Excel file '{target_excel}' not found in the directory.")
        return

    print(f"Loading workbook: {target_excel}...")
    wb = openpyxl.load_workbook(target_excel)
    sheet = wb.active

    # Write Headers to the next available row, or row 1 if empty
    sheet.append(['Hex ID', 'Cell 1 (Bytes 0-1)', 'Cell 2 (Bytes 2-3)', 'Cell 3 (Bytes 4-5)', 'Cell 4 (Bytes 6-7)', 'Source File'])

    total_rows_added = 0

    for file_name in trc_files:
        print(f"Processing trace: {file_name}...")
        with open(file_name, 'r') as infile:
            for line in infile:
                match = regex.search(line)
                if match:
                    # Append matched groups directly to the active worksheet
                    sheet.append([
                        match.group(1), 
                        match.group(2), 
                        match.group(3), 
                        match.group(4), 
                        match.group(5), 
                        file_name
                    ])
                    total_rows_added += 1

    print(f"Saving workbook... (this may take a moment for large datasets)")
    wb.save(target_excel)
    print(f"SUCCESS: {total_rows_added} rows injected into {target_excel}")

if __name__ == "__main__":
    parse_trc_to_xlsx()