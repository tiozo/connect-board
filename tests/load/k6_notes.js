import http from 'k6/http';
import { check, sleep } from 'k6';
import { SharedArray } from 'k6/data';
import { Counter, Trend } from 'k6/metrics';
import exec from 'k6/execution';

const RING_SIZE = 50;
const SEEDED_WALL_MIN = 1000;
const MAX_MEDIA_BYTES = 10485760;
const PLACEHOLDER_HOST = 'api.connect-board.example';
const UUID_RE = /^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$/;
const EXPECTED_NOT_FOUND = http.expectedStatuses(404);

const users = new SharedArray('users', function () {
  if (__ENV.USERS_FILE) {
    return JSON.parse(open(__ENV.USERS_FILE));
  }
  return JSON.parse(__ENV.USERS_JSON || '[]');
});

function loadFixture(path) {
  if (!path) {
    return null;
  }
  try {
    return open(path, 'b');
  } catch (error) {
    return null;
  }
}

const fixtures = {
  jpeg: loadFixture(__ENV.SMALL_JPEG),
  gif: loadFixture(__ENV.HEAVY_GIF),
};

export const options = {
  maxRedirects: 0,
  systemTags: ['status', 'method', 'scenario', 'expected_response', 'check'],
  scenarios: {
    t10_staging_load: {
      executor: 'ramping-vus',
      startVUs: 1,
      gracefulRampDown: '30s',
      stages: [
        { duration: '2m', target: 50 },
        { duration: '30m', target: 50 },
        { duration: '1m', target: 0 },
      ],
    },
  },
  thresholds: {
    'http_req_failed{scenario:t10_staging_load}': ['rate<0.01'],
    assertion_failures: ['count<1'],
    correctness_failures: ['count<1'],
    received_first_page_duration: ['p(95)<400'],
    sent_first_page_duration: ['p(95)<400'],
    note_publish_duration: ['p(95)<700'],
    received_first_page_requests: ['count>0'],
    sent_first_page_requests: ['count>0'],
    older_page_requests: ['count>0'],
    note_publish_requests: ['count>0'],
    jpeg_publish_requests: ['count>0'],
    gif_publish_requests: ['count>0'],
    post_detail_requests: ['count>0'],
    preview_requests: ['count>0'],
    media_requests: ['count>0'],
  },
  setupTimeout: '20m',
};

const assertionFailures = new Counter('assertion_failures');
const correctnessFailures = new Counter('correctness_failures');

function endpointMetrics(prefix) {
  return {
    duration: new Trend(`${prefix}_duration`, true),
    count: new Counter(`${prefix}_requests`),
  };
}

const endpoints = {
  received_first_page: endpointMetrics('received_first_page'),
  sent_first_page: endpointMetrics('sent_first_page'),
  older_page: endpointMetrics('older_page'),
  note_publish: endpointMetrics('note_publish'),
  jpeg_publish: endpointMetrics('jpeg_publish'),
  gif_publish: endpointMetrics('gif_publish'),
  post_detail: endpointMetrics('post_detail'),
  preview: endpointMetrics('preview'),
  media: endpointMetrics('media'),
};

let uuidSequence = 0;

function randomHex(length) {
  const chars = '0123456789abcdef';
  let out = '';
  for (let i = 0; i < length; i += 1) {
    out += chars.charAt(Math.floor(Math.random() * 16));
  }
  return out;
}

function nextUuid() {
  uuidSequence += 1;
  const timestamp = ('000000000000' + Date.now().toString(16)).slice(-12);
  const vu = typeof __VU === 'number' ? __VU : 0;
  const iter = typeof __ITER === 'number' ? __ITER : 0;
  const vuPart = ('0000' + (vu >>> 0).toString(16)).slice(-4);
  const iterPart = ('0000' + (iter >>> 0).toString(16)).slice(-4);
  const seqPart = ('0000' + (uuidSequence >>> 0).toString(16)).slice(-4);
  return `${timestamp.slice(0, 4)}${vuPart}-${timestamp.slice(4, 8)}-4${seqPart.slice(1)}-8${randomHex(3)}-${iterPart}${timestamp.slice(8, 12)}${randomHex(4)}`;
}

function byteLength(value) {
  if (!value) {
    return 0;
  }
  if (typeof value.byteLength === 'number') {
    return value.byteLength;
  }
  return value.length || 0;
}

function hasMagic(bytes, expected) {
  if (!bytes || byteLength(bytes) < expected.length) {
    return false;
  }
  const view = new Uint8Array(bytes);
  for (let i = 0; i < expected.length; i += 1) {
    if (view[i] !== expected[i]) {
      return false;
    }
  }
  return true;
}

function isJpegBytes(bytes) {
  return hasMagic(bytes, [0xFF, 0xD8, 0xFF]);
}

function isGifBytes(bytes) {
  if (!bytes || byteLength(bytes) < 6) {
    return false;
  }
  const view = new Uint8Array(bytes);
  return view[0] === 0x47 && view[1] === 0x49 && view[2] === 0x46 && view[3] === 0x38
    && (view[4] === 0x37 || view[4] === 0x39) && view[5] === 0x61;
}

function contentTypeForKind(kind) {
  if (kind === 'jpeg') {
    return 'image/jpeg';
  }
  if (kind === 'png') {
    return 'image/png';
  }
  if (kind === 'gif') {
    return 'image/gif';
  }
  return '';
}

function isUuid(value) {
  return typeof value === 'string' && UUID_RE.test(value);
}

function authHeaders(user) {
  return { Authorization: `Bearer ${user.token}` };
}

function safeJson(res) {
  try {
    return res.json();
  } catch (error) {
    return null;
  }
}

function headerValue(res, name) {
  const target = name.toLowerCase();
  const headers = res.headers || {};
  for (const key in headers) {
    if (Object.prototype.hasOwnProperty.call(headers, key) && key.toLowerCase() === target) {
      return String(headers[key]);
    }
  }
  return '';
}

function contentTypeOf(res) {
  return headerValue(res, 'Content-Type').toLowerCase();
}

function cacheControlOf(res) {
  return headerValue(res, 'Cache-Control').toLowerCase();
}

function preflightMust(condition, message) {
  if (!condition) {
    throw new Error(`Preflight failed: ${message}`);
  }
  return true;
}

function recordAssertionResult(ok, name) {
  const passed = check(ok, { [name]: (value) => value === true });
  if (!passed) {
    assertionFailures.add(1);
    console.warn(`Assertion failed: ${name}`);
  }
  return passed;
}

function recordCorrect(ok, name) {
  const passed = recordAssertionResult(ok, name);
  if (!passed) {
    correctnessFailures.add(1);
    console.error(`Correctness failure: ${name}`);
    exec.test.abort(`Correctness failure: ${name}`);
  }
  return passed;
}

function recordEndpoint(endpoint, res) {
  const metric = endpoints[endpoint];
  if (!metric) {
    return;
  }
  metric.duration.add(res.timings.duration);
  metric.count.add(1);
}

function validateGuardrails() {
  const raw = (__ENV.BASE_URL || '').trim();
  if (!raw) {
    throw new Error('Preflight failed: BASE_URL is required');
  }
  if (!/^https:\/\/[A-Za-z0-9]([A-Za-z0-9.-]*[A-Za-z0-9])?(:\d{1,5})?\/?$/.test(raw)) {
    throw new Error('Preflight failed: BASE_URL must be a staging HTTPS origin with no path, credentials, query or fragment');
  }
  const normalized = raw.replace(/\/+$/, '');
  const hostPort = normalized.slice('https://'.length);
  const hostname = hostPort.split(':')[0];
  if (hostname.toLowerCase() === PLACEHOLDER_HOST) {
    throw new Error('Preflight failed: replace the placeholder staging hostname');
  }
  const confirmation = (__ENV.CONFIRM_STAGING || '').trim();
  if (!confirmation) {
    throw new Error('Preflight failed: CONFIRM_STAGING must be set to the staging hostname');
  }
  if (confirmation.toLowerCase() !== hostname.toLowerCase()) {
    throw new Error(`Preflight failed: CONFIRM_STAGING does not match staging host ${hostname}`);
  }
  return normalized;
}

function validateUsers() {
  if (!users || typeof users.length !== 'number' || users.length !== RING_SIZE) {
    throw new Error(`Preflight failed: exactly ${RING_SIZE} distinct ring accounts are required; got ${users ? users.length : 0}`);
  }
  const seenIds = {};
  const seenTokens = {};
  for (let i = 0; i < RING_SIZE; i += 1) {
    const user = users[i];
    if (!user || !isUuid(user.accountId)) {
      throw new Error(`Preflight failed: ring account ${i} has an invalid accountId`);
    }
    if (typeof user.token !== 'string' || user.token.trim().length === 0) {
      throw new Error(`Preflight failed: ring account ${i} has no bearer token`);
    }
    const accountId = user.accountId.toLowerCase();
    if (seenIds[accountId]) {
      throw new Error(`Preflight failed: duplicate accountId at ring account ${i}`);
    }
    if (seenTokens[user.token]) {
      throw new Error(`Preflight failed: duplicate bearer token at ring account ${i}`);
    }
    seenIds[accountId] = true;
    seenTokens[user.token] = true;
  }
}

function validateFixtures() {
  preflightMust(fixtures.jpeg !== null, 'SMALL_JPEG fixture is required and must be readable');
  preflightMust(fixtures.gif !== null, 'HEAVY_GIF fixture is required and must be readable');
  preflightMust(byteLength(fixtures.jpeg) > 0 && byteLength(fixtures.jpeg) <= MAX_MEDIA_BYTES,
    'SMALL_JPEG must be between 1 byte and 10 MiB');
  preflightMust(byteLength(fixtures.gif) > 0 && byteLength(fixtures.gif) <= MAX_MEDIA_BYTES,
    'HEAVY_GIF must be between 1 byte and 10 MiB');
  preflightMust(isJpegBytes(fixtures.jpeg), 'SMALL_JPEG does not contain JPEG magic bytes');
  preflightMust(isGifBytes(fixtures.gif), 'HEAVY_GIF does not contain GIF magic bytes');
}

function isNewerOrEqual(a, b) {
  const aTime = Date.parse(a.createdAt);
  const bTime = Date.parse(b.createdAt);
  if (Number.isNaN(aTime) || Number.isNaN(bTime)) {
    return false;
  }
  // Public timestamps omit microseconds. Only the DB-backed test knows true ties.
  return aTime >= bTime;
}

function validateMediaMetadata(label, media, postId, expectedKind, assertCorrect) {
  if (media === null) {
    return assertCorrect(expectedKind === null, `${label}: media must be null for note-only post`);
  }
  if (!assertCorrect(media && typeof media === 'object' && !Array.isArray(media), `${label}: media object`)) {
    return false;
  }
  const kind = expectedKind === null ? media.kind : expectedKind;
  if (!assertCorrect(kind === 'jpeg' || kind === 'png' || kind === 'gif', `${label}: supported media kind`)) {
    return false;
  }
  if (!assertCorrect(media.kind === kind, `${label}: media.kind ${kind}`)) {
    return false;
  }
  if (!assertCorrect(media.contentType === contentTypeForKind(kind), `${label}: media.contentType ${contentTypeForKind(kind)}`)) {
    return false;
  }
  if (kind === 'gif') {
    if (!assertCorrect(typeof media.frameCount === 'number' && media.frameCount >= 2 && Math.floor(media.frameCount) === media.frameCount,
      `${label}: animated GIF frameCount >= 2`)) {
      return false;
    }
  } else if (!assertCorrect(media.frameCount === 1, `${label}: still image frameCount 1`)) {
    return false;
  }
  if (!assertCorrect(typeof media.sizeBytes === 'number' && media.sizeBytes > 0
    && media.sizeBytes <= MAX_MEDIA_BYTES && Math.floor(media.sizeBytes) === media.sizeBytes,
  `${label}: media.sizeBytes within 10 MiB`)) {
    return false;
  }
  if (!assertCorrect(typeof media.width === 'number' && media.width > 0 && Math.floor(media.width) === media.width,
    `${label}: media.width`)) {
    return false;
  }
  if (!assertCorrect(typeof media.height === 'number' && media.height > 0 && Math.floor(media.height) === media.height,
    `${label}: media.height`)) {
    return false;
  }
  if (!assertCorrect(media.previewPath === `/v1/posts/${postId}/preview`, `${label}: previewPath`)) {
    return false;
  }
  if (!assertCorrect(media.mediaPath === `/v1/posts/${postId}/media`, `${label}: mediaPath`)) {
    return false;
  }
  return true;
}

function validatePreviewItem(label, item, listKind, assertCorrect) {
  if (!assertCorrect(item && typeof item === 'object' && !Array.isArray(item), `${label}: item object`)) {
    return false;
  }
  const id = item.id;
  if (!assertCorrect(isUuid(id), `${label}: item id UUID`)) {
    return false;
  }
  if (!assertCorrect(typeof item.createdAt === 'string' && !Number.isNaN(Date.parse(item.createdAt)),
    `${label}: item createdAt RFC3339`)) {
    return false;
  }
  if (listKind === 'received') {
    if (!assertCorrect(item.sender && isUuid(item.sender.id), `${label}: item sender id`)) {
      return false;
    }
  } else if (listKind === 'sent') {
    if (!assertCorrect(item.recipient && isUuid(item.recipient.id), `${label}: item recipient id`)) {
      return false;
    }
  }
  if (!assertCorrect(item.notePreview === null
    || (typeof item.notePreview === 'string' && Array.from(item.notePreview).length <= 160),
  `${label}: notePreview null or <=160 chars`)) {
    return false;
  }
  if (item.media === null) {
    if (!assertCorrect(typeof item.notePreview === 'string' && item.notePreview.length > 0,
      `${label}: note-only preview has notePreview`)) {
      return false;
    }
  } else if (!validateMediaMetadata(label, item.media, id, null, assertCorrect)) {
    return false;
  }
  return true;
}

function validatePage(label, page, maxItems, previousLast, listKind, assertCorrect) {
  if (!assertCorrect(page && typeof page === 'object' && Array.isArray(page.items), `${label}: items array`)) {
    return null;
  }
  if (!assertCorrect(page.items.length <= maxItems, `${label}: item count <= ${maxItems}`)) {
    return null;
  }
  const nextCursor = page.nextCursor;
  if (!assertCorrect(nextCursor === null
    || (typeof nextCursor === 'string' && nextCursor.length > 0 && nextCursor.length <= 2048),
  `${label}: nextCursor null or bounded string`)) {
    return null;
  }
  const seen = {};
  let previous = previousLast || null;
  for (let i = 0; i < page.items.length; i += 1) {
    const item = page.items[i];
    if (!validatePreviewItem(label, item, listKind, assertCorrect)) {
      return null;
    }
    const canonicalId = item.id.toLowerCase();
    if (!assertCorrect(!seen[canonicalId], `${label}: unique item id at index ${i}`)) {
      return null;
    }
    seen[canonicalId] = true;
    if (previous && !assertCorrect(isNewerOrEqual(previous, item), `${label}: descending timestamps`)) {
      return null;
    }
    previous = item;
  }
  return { items: page.items, nextCursor, last: previous };
}

function validatePostFields(label, post, senderId, recipientId, note, expectedKind, assertCorrect) {
  if (!assertCorrect(post && typeof post === 'object' && !Array.isArray(post), `${label}: post object`)) {
    return false;
  }
  if (!assertCorrect(isUuid(post.id), `${label}: post id UUID`)) {
    return false;
  }
  if (!assertCorrect(post.sender && post.sender.id === senderId, `${label}: sender id`)) {
    return false;
  }
  if (!assertCorrect(post.recipient && post.recipient.id === recipientId, `${label}: recipient id`)) {
    return false;
  }
  if (!assertCorrect(post.note === note, `${label}: full note matches`)) {
    return false;
  }
  if (!assertCorrect(typeof post.createdAt === 'string' && !Number.isNaN(Date.parse(post.createdAt)),
    `${label}: createdAt RFC3339`)) {
    return false;
  }
  if (expectedKind === null) {
    if (!assertCorrect(post.media === null, `${label}: media null for note-only post`)) {
      return false;
    }
  } else if (!validateMediaMetadata(label, post.media, post.id, expectedKind, assertCorrect)) {
    return false;
  }
  return true;
}

function validateCreatedResponse(label, res, sender, recipient, note, expectedKind, expectedStatus, expectReplay, assertStatus, assertCorrect) {
  if (!assertStatus(res.status === expectedStatus, `${label}: status ${expectedStatus}`)) {
    return null;
  }
  const post = safeJson(res);
  if (!assertCorrect(post !== null, `${label}: valid JSON body`)) {
    return null;
  }
  if (!validatePostFields(label, post, sender.accountId, recipient.accountId, note, expectedKind, assertCorrect)) {
    return null;
  }
  if (!assertCorrect(headerValue(res, 'Location') === `/v1/posts/${post.id}`, `${label}: Location header`)) {
    return null;
  }
  const expectedReplay = expectReplay ? 'true' : 'false';
  if (!assertCorrect(headerValue(res, 'Idempotency-Replayed').toLowerCase() === expectedReplay,
    `${label}: Idempotency-Replayed ${expectedReplay}`)) {
    return null;
  }
  return post;
}

function verifyReceivedContent(baseUrl, label, postId, sender, recipient, note, expectedKind, assertStatus, assertCorrect, onRequest) {
  const detailRes = http.get(`${baseUrl}/v1/posts/${postId}`, {
    headers: authHeaders(recipient),
    tags: { endpoint: 'post_detail' },
  });
  if (onRequest) {
    onRequest('post_detail', detailRes);
  }
  if (!assertStatus(detailRes.status === 200, `${label}: recipient detail status 200`)) {
    return false;
  }
  const detail = safeJson(detailRes);
  if (!assertCorrect(detail !== null && detail.id === postId, `${label}: recipient detail ID`)) {
    return false;
  }
  if (!validatePostFields(`${label} detail`, detail, sender.accountId, recipient.accountId, note, expectedKind, assertCorrect)) {
    return false;
  }
  if (expectedKind === null) {
    return true;
  }
  const media = detail.media;
  const previewRes = http.get(`${baseUrl}${media.previewPath}`, {
    headers: authHeaders(recipient),
    responseType: 'binary',
    tags: { endpoint: 'preview' },
  });
  if (onRequest) {
    onRequest('preview', previewRes);
  }
  if (!assertStatus(previewRes.status === 200, `${label}: preview status 200`)) {
    return false;
  }
  if (!assertCorrect(contentTypeOf(previewRes).indexOf('image/jpeg') === 0, `${label}: preview content-type image/jpeg`)) {
    return false;
  }
  if (!assertCorrect(cacheControlOf(previewRes).indexOf('private') !== -1
    && cacheControlOf(previewRes).indexOf('no-store') !== -1,
  `${label}: preview Cache-Control private no-store`)) {
    return false;
  }
  if (!assertCorrect(headerValue(previewRes, 'X-Content-Type-Options').toLowerCase() === 'nosniff',
    `${label}: preview nosniff`)) {
    return false;
  }
  if (!assertCorrect(isJpegBytes(previewRes.body), `${label}: preview JPEG bytes`)) {
    return false;
  }
  const expectedMediaType = contentTypeForKind(expectedKind);
  const mediaRes = http.get(`${baseUrl}${media.mediaPath}`, {
    headers: authHeaders(recipient),
    responseType: 'binary',
    tags: { endpoint: 'media' },
  });
  if (onRequest) {
    onRequest('media', mediaRes);
  }
  if (!assertStatus(mediaRes.status === 200, `${label}: media status 200`)) {
    return false;
  }
  if (!assertCorrect(contentTypeOf(mediaRes).indexOf(expectedMediaType) === 0,
    `${label}: media content-type ${expectedMediaType}`)) {
    return false;
  }
  if (!assertCorrect(cacheControlOf(mediaRes).indexOf('private') !== -1
    && cacheControlOf(mediaRes).indexOf('no-store') !== -1,
  `${label}: media Cache-Control private no-store`)) {
    return false;
  }
  if (!assertCorrect(headerValue(mediaRes, 'X-Content-Type-Options').toLowerCase() === 'nosniff',
    `${label}: media nosniff`)) {
    return false;
  }
  if (expectedKind === 'jpeg') {
    if (!assertCorrect(isJpegBytes(mediaRes.body), `${label}: media JPEG bytes`)) {
      return false;
    }
  } else if (expectedKind === 'gif') {
    if (!assertCorrect(isGifBytes(mediaRes.body), `${label}: media GIF bytes`)) {
      return false;
    }
  } else if (!assertCorrect(isJpegBytes(mediaRes.body), `${label}: media JPEG bytes`)) {
    return false;
  }
  if (!assertCorrect(byteLength(mediaRes.body) === media.sizeBytes, `${label}: media size matches metadata`)) {
    return false;
  }
  return true;
}

function verifyThirdAccountNotFound(baseUrl, label, postId, third, assertStatus, assertCorrect) {
  const params = {
    headers: authHeaders(third),
    tags: { endpoint: 'preflight_privacy' },
  };
  if (EXPECTED_NOT_FOUND) {
    params.responseCallback = EXPECTED_NOT_FOUND;
  }
  const res = http.get(`${baseUrl}/v1/posts/${postId}`, params);
  if (!assertStatus(res.status === 404, `${label}: third-account detail 404`)) {
    return false;
  }
  const body = safeJson(res);
  if (!assertCorrect(body !== null && body.code === 'post_not_found', `${label}: third-account generic post_not_found`)) {
    return false;
  }
  return true;
}

function verifyThirdResourceNotFound(baseUrl, label, path, third, assertStatus, assertCorrect) {
  const params = {
    headers: authHeaders(third),
    tags: { endpoint: 'preflight_privacy' },
  };
  if (EXPECTED_NOT_FOUND) {
    params.responseCallback = EXPECTED_NOT_FOUND;
  }
  const res = http.get(`${baseUrl}${path}`, params);
  if (!assertStatus(res.status === 404, `${label}: third-account resource 404`)) {
    return false;
  }
  const body = safeJson(res);
  if (!assertCorrect(body !== null && body.code === 'post_not_found', `${label}: third-account resource generic post_not_found`)) {
    return false;
  }
  return true;
}

function verifyReceivedListContains(baseUrl, label, recipient, postId) {
  const res = http.get(`${baseUrl}/v1/posts/received?limit=24`, {
    headers: authHeaders(recipient),
    tags: { endpoint: 'preflight_received' },
  });
  preflightMust(res.status === 200, `${label}: received list status ${res.status}`);
  const page = safeJson(res);
  preflightMust(page !== null, `${label}: received list JSON`);
  const parsed = validatePage(`${label} received list`, page, 24, null, 'received', preflightMust);
  preflightMust(parsed !== null, `${label}: received list shape`);
  let matches = 0;
  for (let i = 0; i < parsed.items.length; i += 1) {
    if (parsed.items[i].id.toLowerCase() === postId.toLowerCase()) {
      matches += 1;
    }
  }
  preflightMust(matches === 1, `${label}: post appears exactly once in received first page (found ${matches})`);
}

function verifySeededWall(baseUrl, user, index) {
  let cursor = null;
  let count = 0;
  let pages = 0;
  let previousLast = null;
  const seen = {};
  while (count < SEEDED_WALL_MIN) {
    const query = cursor
      ? `?limit=50&cursor=${encodeURIComponent(cursor)}`
      : '?limit=50';
    const res = http.get(`${baseUrl}/v1/posts/received${query}`, {
      headers: authHeaders(user),
      tags: { endpoint: 'preflight_wall' },
    });
    preflightMust(res.status === 200, `seeded wall account ${index}: received page status ${res.status}`);
    const page = safeJson(res);
    preflightMust(page !== null, `seeded wall account ${index}: received page JSON`);
    const parsed = validatePage(`seeded wall account ${index} page ${pages}`, page, 50, previousLast, 'received', preflightMust);
    preflightMust(parsed !== null, `seeded wall account ${index}: received page shape`);
    for (let i = 0; i < parsed.items.length; i += 1) {
      const canonicalId = parsed.items[i].id.toLowerCase();
      preflightMust(!seen[canonicalId], `seeded wall account ${index}: duplicate post id across pages`);
      seen[canonicalId] = true;
    }
    count += parsed.items.length;
    previousLast = parsed.last || previousLast;
    pages += 1;
    if (!parsed.nextCursor) {
      break;
    }
    preflightMust(pages < 500, `seeded wall account ${index}: pagination did not terminate`);
    cursor = parsed.nextCursor;
  }
  preflightMust(count >= SEEDED_WALL_MIN,
    `seeded wall account ${index}: received wall has ${count} posts; at least ${SEEDED_WALL_MIN} required`);
}

function buildNoteRequest(baseUrl, sender, recipient, note, idempotencyKey, endpoint) {
  const boundary = `----connectBoardK6${randomHex(24)}`;
  let body = `--${boundary}\r\n`;
  body += 'Content-Disposition: form-data; name="recipientId"\r\n\r\n';
  body += `${recipient.accountId}\r\n`;
  body += `--${boundary}\r\n`;
  body += 'Content-Disposition: form-data; name="note"\r\n\r\n';
  body += `${note}\r\n`;
  body += `--${boundary}--\r\n`;
  return {
    url: `${baseUrl}/v1/posts`,
    body,
    params: {
      headers: {
        ...authHeaders(sender),
        'Content-Type': `multipart/form-data; boundary=${boundary}`,
        'Idempotency-Key': idempotencyKey,
      },
      tags: { endpoint: endpoint || 'note_publish' },
    },
  };
}

function buildMediaRequest(baseUrl, sender, recipient, note, fixtureBytes, filename, contentType, idempotencyKey, endpoint) {
  const payload = { recipientId: recipient.accountId };
  if (note) {
    payload.note = note;
  }
  payload.attachment = http.file(fixtureBytes, filename, contentType);
  return {
    url: `${baseUrl}/v1/posts`,
    payload,
    params: {
      headers: {
        ...authHeaders(sender),
        'Idempotency-Key': idempotencyKey,
      },
      tags: { endpoint: endpoint || 'media_publish' },
    },
  };
}

function preflightSendNote(baseUrl, sender, recipient, third, note, key) {
  const request = buildNoteRequest(baseUrl, sender, recipient, note, key, 'preflight_note');
  const createdRes = http.post(request.url, request.body, request.params);
  const created = validateCreatedResponse('preflight note send', createdRes, sender, recipient, note, null, 201, false, preflightMust, preflightMust);
  preflightMust(created !== null, 'preflight note send returned no post');
  const retryRes = http.post(request.url, request.body, request.params);
  const retry = validateCreatedResponse('preflight note retry', retryRes, sender, recipient, note, null, 200, true, preflightMust, preflightMust);
  preflightMust(retry !== null, 'preflight note retry returned no post');
  preflightMust(retry.id === created.id, 'preflight note retry changed post id');
  preflightMust(verifyReceivedContent(baseUrl, 'preflight note', created.id, sender, recipient, note, null, preflightMust, preflightMust, null),
    'preflight note recipient verification failed');
  verifyReceivedListContains(baseUrl, 'preflight note', recipient, created.id);
  preflightMust(verifyThirdAccountNotFound(baseUrl, 'preflight note', created.id, third, preflightMust, preflightMust),
    'preflight note privacy check failed');
  return created;
}

function preflightSendMedia(baseUrl, sender, recipient, third, note, fixtureBytes, filename, contentType, expectedKind, key) {
  const request = buildMediaRequest(baseUrl, sender, recipient, note, fixtureBytes, filename, contentType, key, `preflight_${expectedKind}`);
  const createdRes = http.post(request.url, request.payload, request.params);
  const created = validateCreatedResponse(`preflight ${expectedKind} send`, createdRes, sender, recipient, note, expectedKind, 201, false, preflightMust, preflightMust);
  preflightMust(created !== null, `preflight ${expectedKind} send returned no post`);
  const retryRequest = buildMediaRequest(baseUrl, sender, recipient, note, fixtureBytes, filename, contentType, key, `preflight_${expectedKind}`);
  const retryRes = http.post(retryRequest.url, retryRequest.payload, retryRequest.params);
  const retry = validateCreatedResponse(`preflight ${expectedKind} retry`, retryRes, sender, recipient, note, expectedKind, 200, true, preflightMust, preflightMust);
  preflightMust(retry !== null, `preflight ${expectedKind} retry returned no post`);
  preflightMust(retry.id === created.id, `preflight ${expectedKind} retry changed post id`);
  preflightMust(verifyReceivedContent(baseUrl, `preflight ${expectedKind}`, created.id, sender, recipient, note, expectedKind,
    preflightMust, preflightMust, null), `preflight ${expectedKind} recipient verification failed`);
  verifyReceivedListContains(baseUrl, `preflight ${expectedKind}`, recipient, created.id);
  preflightMust(verifyThirdAccountNotFound(baseUrl, `preflight ${expectedKind}`, created.id, third, preflightMust, preflightMust),
    `preflight ${expectedKind} detail privacy check failed`);
  preflightMust(verifyThirdResourceNotFound(baseUrl, `preflight ${expectedKind} preview`, `/v1/posts/${created.id}/preview`, third,
    preflightMust, preflightMust), `preflight ${expectedKind} preview privacy check failed`);
  preflightMust(verifyThirdResourceNotFound(baseUrl, `preflight ${expectedKind} media`, `/v1/posts/${created.id}/media`, third,
    preflightMust, preflightMust), `preflight ${expectedKind} media privacy check failed`);
  return created;
}

function runPreflight(baseUrl) {
  const runId = `t10-${Date.now().toString(36)}-${randomHex(6)}`;
  for (let i = 0; i < RING_SIZE; i += 1) {
    const res = http.get(`${baseUrl}/v1/me`, {
      headers: authHeaders(users[i]),
      tags: { endpoint: 'preflight_me' },
    });
    preflightMust(res.status === 200, `ring account ${i}: GET /v1/me status ${res.status}`);
    const me = safeJson(res);
    preflightMust(me !== null && typeof me.id === 'string' && me.id.toLowerCase() === users[i].accountId.toLowerCase(),
      `ring account ${i}: GET /v1/me id does not match configured accountId`);
  }
  for (let i = 0; i < RING_SIZE; i += 1) {
    const next = users[(i + 1) % RING_SIZE];
    const res = http.get(`${baseUrl}/v1/friends`, {
      headers: authHeaders(users[i]),
      tags: { endpoint: 'preflight_friends' },
    });
    preflightMust(res.status === 200, `ring account ${i}: GET /v1/friends status ${res.status}`);
    const friends = safeJson(res);
    preflightMust(friends !== null && Array.isArray(friends.items), `ring account ${i}: GET /v1/friends JSON`);
    let linked = false;
    for (let j = 0; j < friends.items.length; j += 1) {
      const item = friends.items[j];
      if (item && item.friend && typeof item.friend.id === 'string'
        && item.friend.id.toLowerCase() === next.accountId.toLowerCase()) {
        linked = true;
        break;
      }
    }
    preflightMust(linked, `ring account ${i} is not connected to ring account ${(i + 1) % RING_SIZE}`);
  }
  for (let i = 0; i < RING_SIZE; i += 1) {
    verifySeededWall(baseUrl, users[i], i);
  }
  const sender = users[0];
  const recipient = users[1];
  const third = users[2];
  preflightSendNote(baseUrl, sender, recipient, third, `preflight-note-${runId}`, nextUuid());
  preflightSendMedia(baseUrl, sender, recipient, third, `preflight-jpeg-${runId}`, fixtures.jpeg, 'sample.jpg', 'image/jpeg', 'jpeg', nextUuid());
  preflightSendMedia(baseUrl, sender, recipient, third, `preflight-gif-${runId}`, fixtures.gif, 'heavy.gif', 'image/gif', 'gif', nextUuid());
  console.log(`Preflight OK: ${RING_SIZE} connected ring accounts, >=${SEEDED_WALL_MIN} received posts on each wall, note/JPEG/GIF sends and idempotent retries verified`);
  return { baseUrl, runId };
}

export function setup() {
  const baseUrl = validateGuardrails();
  validateUsers();
  validateFixtures();
  return runPreflight(baseUrl);
}

export default function (data) {
  const baseUrl = data.baseUrl;
  const runId = data.runId;
  const ringIndex = (__VU - 1) % RING_SIZE;
  const user = users[ringIndex];
  const friend = users[(ringIndex + 1) % RING_SIZE];
  const headers = authHeaders(user);
  const cycle = (__ITER + __VU) % 10;

  const firstRes = http.get(`${baseUrl}/v1/posts/received?limit=24`, {
    headers,
    tags: { endpoint: 'received_first_page' },
  });
  recordEndpoint('received_first_page', firstRes);
  let firstPage = null;
  if (recordAssertionResult(firstRes.status === 200, 'received first page: status 200')) {
    const firstJson = safeJson(firstRes);
    if (recordCorrect(firstJson !== null, 'received first page: valid JSON')) {
      firstPage = validatePage('received first page', firstJson, 24, null, 'received', recordCorrect);
      recordCorrect(firstPage.items.length === 24 && !!firstPage.nextCursor, 'seeded first page complete');
    }
  }

  if ((__ITER + __VU) % 4 === 0) {
    const sentRes = http.get(`${baseUrl}/v1/posts/sent?limit=24`, {
      headers,
      tags: { endpoint: 'sent_first_page' },
    });
    recordEndpoint('sent_first_page', sentRes);
    if (recordAssertionResult(sentRes.status === 200, 'sent first page: status 200')) {
      const sentJson = safeJson(sentRes);
      if (recordCorrect(sentJson !== null, 'sent first page: valid JSON')) {
        validatePage('sent first page', sentJson, 24, null, 'sent', recordCorrect);
      }
    }
  }

  const note = `load-${runId}-vu${__VU}-it${__ITER}`;
  let expectedKind = null;
  let post = null;
  if (cycle < 6) {
    expectedKind = null;
    const request = buildNoteRequest(baseUrl, user, friend, note, nextUuid(), 'note_publish');
    const res = http.post(request.url, request.body, request.params);
    recordEndpoint('note_publish', res);
    post = validateCreatedResponse('note send', res, user, friend, note, null, 201, false, recordAssertionResult, recordCorrect);
  } else if (cycle < 9) {
    expectedKind = 'jpeg';
    const request = buildMediaRequest(baseUrl, user, friend, note, fixtures.jpeg, 'sample.jpg', 'image/jpeg', nextUuid(), 'jpeg_publish');
    const res = http.post(request.url, request.payload, request.params);
    recordEndpoint('jpeg_publish', res);
    post = validateCreatedResponse('jpeg send', res, user, friend, note, 'jpeg', 201, false, recordAssertionResult, recordCorrect);
  } else {
    expectedKind = 'gif';
    const request = buildMediaRequest(baseUrl, user, friend, note, fixtures.gif, 'heavy.gif', 'image/gif', nextUuid(), 'gif_publish');
    const res = http.post(request.url, request.payload, request.params);
    recordEndpoint('gif_publish', res);
    post = validateCreatedResponse('gif send', res, user, friend, note, 'gif', 201, false, recordAssertionResult, recordCorrect);
  }

  if (post !== null && isUuid(post.id)) {
    verifyReceivedContent(baseUrl, `${expectedKind || 'note'} received`, post.id, user, friend, note, expectedKind,
      recordAssertionResult, recordCorrect, recordEndpoint);
  }

  if (firstPage !== null && firstPage.nextCursor) {
    const olderRes = http.get(
      `${baseUrl}/v1/posts/received?limit=24&cursor=${encodeURIComponent(firstPage.nextCursor)}`,
      {
        headers,
        tags: { endpoint: 'older_page' },
      },
    );
    recordEndpoint('older_page', olderRes);
    if (recordAssertionResult(olderRes.status === 200, 'older page: status 200')) {
      const olderJson = safeJson(olderRes);
      if (recordCorrect(olderJson !== null, 'older page: valid JSON')) {
        const olderPage = validatePage('older page', olderJson, 24, firstPage.last, 'received', recordCorrect);
        if (olderPage !== null) {
          recordCorrect(olderPage.items.length === 24, 'seeded older page complete');
          const firstIds = {};
          for (let i = 0; i < firstPage.items.length; i += 1) {
            firstIds[firstPage.items[i].id.toLowerCase()] = true;
          }
          for (let i = 0; i < olderPage.items.length; i += 1) {
            recordCorrect(!firstIds[olderPage.items[i].id.toLowerCase()], 'older page: no duplicate id from first page');
          }
        }
      }
    }
  }

  sleep(1);
}
