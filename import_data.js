// Parse Alipay CSV and WeChat XLSX, generate SQL for database import
const fs = require('fs');
const path = require('path');

// ─── Alipay CSV parsing ───
const iconv = require('iconv-lite');

function parseAlipayCsv(filePath) {
  const raw = fs.readFileSync(filePath);
  const data = iconv.decode(raw, 'gbk');
  const lines = data.split('\n').map(l => l.trim()).filter(l => l.length > 0);

  const results = [];
  let started = false;

  for (const line of lines) {
    // Skip header lines until we find the column header
    if (line.includes('交易时间,交易分类,交易对方')) {
      started = true;
      continue;
    }
    if (!started) continue;

    // Parse CSV line (simple parser, handles basic cases)
    const cols = parseCsvLine(line);
    if (cols.length < 7) continue;

    const time = cols[0].trim();
    const category = cols[1].trim();
    const direction = cols[5].trim(); // 收/支
    const amountStr = cols[6].trim();
    const remark = cols[4].trim(); // 商品说明

    // Only keep 支出 (expense) records
    if (direction !== '支出') continue;

    // Only keep specified categories
    const catMap = {
      '餐饮美食': 7,    // 餐饮
      '日用百货': 9,    // 购物
      '交通出行': 8,    // 交通
    };

    const catId = catMap[category];
    if (!catId) continue;

    const amount = parseFloat(amountStr);
    if (isNaN(amount) || amount <= 0) continue;

    results.push({ time, category, catId, amount, remark, source: 'alipay' });
  }

  return results;
}

function parseCsvLine(line) {
  const result = [];
  let current = '';
  let inQuotes = false;

  for (let i = 0; i < line.length; i++) {
    const ch = line[i];
    if (ch === '"') {
      if (inQuotes && i + 1 < line.length && line[i + 1] === '"') {
        current += '"';
        i++;
      } else {
        inQuotes = !inQuotes;
      }
    } else if (ch === ',' && !inQuotes) {
      result.push(current);
      current = '';
    } else {
      current += ch;
    }
  }
  result.push(current);
  return result;
}

// ─── WeChat XLSX parsing ───
function parseWechatXlsx(filePath) {
  const tmpDir = path.join(__dirname, '_xlsx_tmp');
  if (!fs.existsSync(tmpDir)) fs.mkdirSync(tmpDir);

  // Extract
  require('child_process').execSync(
    `unzip -o "${filePath}" "xl/sharedStrings.xml" "xl/worksheets/sheet1.xml" -d "${tmpDir}"`,
    { stdio: 'pipe' }
  );

  // Read shared strings
  const ssXml = fs.readFileSync(path.join(tmpDir, 'xl/sharedStrings.xml'), 'utf-8');
  const strings = [];
  const ssRegex = /<si><t[^>]*>([^<]*)<\/t><\/si>/g;
  let match;
  while ((match = ssRegex.exec(ssXml)) !== null) {
    strings.push(match[1].replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&#39;/g, "'"));
  }

  // Read sheet data
  const sheetXml = fs.readFileSync(path.join(tmpDir, 'xl/worksheets/sheet1.xml'), 'utf-8');

  // Parse rows - find all row elements
  const results = [];
  const rowRegex = /<row[^>]*>([\s\S]*?)<\/row>/g;

  while ((match = rowRegex.exec(sheetXml)) !== null) {
    const rowXml = match[1];
    const rowMatch = match[0].match(/r="(\d+)"/);
    const rowNum = rowMatch ? parseInt(rowMatch[1]) : 0;

    // Data rows start at row 19 (after headers)
    if (rowNum < 19) continue;

    // Parse cells
    const cells = [];
    const cellRegex = /<c[^>]*>([\s\S]*?)<\/c>/g;
    let cellMatch;

    while ((cellMatch = cellRegex.exec(rowXml)) !== null) {
      const cellXml = cellMatch[0];
      const refMatch = cellXml.match(/r="([A-Z]+)(\d+)"/);
      if (!refMatch) continue;
      const col = refMatch[1];

      // Check for shared string (t="s") or inline number
      const isString = cellXml.includes('t="s"');
      const vMatch = cellXml.match(/<v>([^<]*)<\/v>/);
      const v = vMatch ? vMatch[1] : '';

      if (isString) {
        cells.push({ col, value: strings[parseInt(v)] || v });
      } else {
        cells.push({ col, value: v });
      }
    }

    if (cells.length === 0) continue;

    // Map columns A-K
    const colMap = {};
    cells.forEach(c => { colMap[c.col] = c.value; });

    const timeVal = colMap['A'] || '';
    const typeVal = colMap['B'] || '';
    const amountVal = colMap['F'] || '';
    const remarkVal = colMap['D'] || '';
    const directionVal = colMap['E'] || '';
    const counterParty = colMap['C'] || '';

    // Only 商户消费 type, only 支出
    if (typeVal !== '商户消费' || directionVal !== '支出') continue;

    // Convert Excel serial date to datetime
    const dateVal = parseFloat(timeVal);
    if (isNaN(dateVal)) continue;

    // Excel date to JS date
    const epoch = new Date(1899, 11, 30);
    const d = new Date(epoch.getTime() + dateVal * 86400000);
    const timeStr = `${d.getFullYear()}-${String(d.getMonth()+1).padStart(2,'0')}-${String(d.getDate()).padStart(2,'0')} ${String(d.getHours()).padStart(2,'0')}:${String(d.getMinutes()).padStart(2,'0')}:${String(d.getSeconds()).padStart(2,'0')}`;

    const amount = parseFloat(amountVal);
    if (isNaN(amount) || amount <= 0) continue;

    // Determine category based on merchant/goods description
    const desc = remarkVal + ' ' + counterParty;
    let catId = 18; // default: 其他支出
    if (/餐饮|食堂|饭|餐|外卖|早餐|午餐|晚餐|小吃|美食|水吧|水饺|面包|蛋糕|奶茶|咖啡|便利店|超市/.test(desc)) {
      catId = 7; // 餐饮
    } else if (/交通|地铁|公交|打车|滴滴|出租/ .test(desc)) {
      catId = 8; // 交通
    } else if (/购物|超市|百货|日用品|商品|服装|衣服|鞋/.test(desc)) {
      catId = 9; // 购物
    }

    results.push({ time: timeStr, category: typeVal, catId, amount, remark: remarkVal || counterParty, source: 'wechat' });
  }

  // Cleanup
  fs.rmSync(tmpDir, { recursive: true, force: true });

  return results;
}

// ─── Main ───
const alipayFile = "D:/TOOL/QQtrash/支付宝交易明细(20260401-20260501).csv";
const wechatFile = "D:/TOOL/QQtrash/微信支付账单流水文件(20260401-20260501)_20260501162659.xls.xlsx";

console.log("=== Parsing Alipay CSV ===");
const alipayRecords = parseAlipayCsv(alipayFile);
console.log(`Found ${alipayRecords.length} Alipay records`);

console.log("=== Parsing WeChat XLSX ===");
const wechatRecords = parseWechatXlsx(wechatFile);
console.log(`Found ${wechatRecords.length} WeChat records`);

// Combine all records, sorted by time
const allRecords = [...alipayRecords, ...wechatRecords].sort((a, b) => a.time.localeCompare(b.time));

// Generate SQL
console.log("\n=== Generated SQL ===");
console.log("BEGIN TRANSACTION;");
console.log("DELETE FROM record WHERE user_id=1;");

let seqId = 1;
for (const r of allRecords) {
  const remark = r.remark.replace(/'/g, "''");
  const payWay = r.source === 'wechat' ? '微信' : '支付宝';
  console.log(`INSERT INTO record(record_id,user_id,book_id,category_id,type,amount,record_time,remark,pay_way,create_time) VALUES(${seqId++},1,1,${r.catId},2,${r.amount.toFixed(2)},'${r.time}','${remark}','${payWay}','2026-05-01 16:30:00');`);
}

console.log("COMMIT;");
