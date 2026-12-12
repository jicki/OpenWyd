package gateway

import (
	"errors"
	"sync"
	"time"
)

const (
	defaultMaxTrackedIPs = 10000
	defaultBucketTTL     = 10 * time.Minute
)

var (
	// ErrMaxConnectionsReached indicates the global concurrent connection cap is full.
	ErrMaxConnectionsReached = errors.New("gateway: max concurrent connections reached")
	// ErrRateLimitExceeded indicates a client IP exceeded its connection rate or per-IP cap.
	ErrRateLimitExceeded = errors.New("gateway: client connection rate limit exceeded")
)

type tokenBucket struct {
	tokens   float64
	lastTick time.Time
	lastSeen time.Time
}

// connLimiter enforces global concurrency, per-IP concurrency, and per-IP token-bucket
// connection rate limiting with bounded memory via stale-TTL and inactive-LRU eviction.
type connLimiter struct {
	mu            sync.Mutex
	maxGlobal     int
	maxPerIP      int
	ratePerSec    float64
	burst         float64
	maxTrackedIPs int
	staleAfter    time.Duration
	lastSweep     time.Time
	activeGlobal  int
	activePerIP   map[string]int
	buckets       map[string]*tokenBucket
	now           func() time.Time
}

func newConnLimiter(maxGlobal, maxPerIP int, ratePerSec float64, burst int) *connLimiter {
	if burst <= 0 && ratePerSec > 0 {
		burst = 1
	}
	return &connLimiter{
		maxGlobal:     maxGlobal,
		maxPerIP:      maxPerIP,
		ratePerSec:    ratePerSec,
		burst:         float64(burst),
		maxTrackedIPs: defaultMaxTrackedIPs,
		staleAfter:    defaultBucketTTL,
		activePerIP:   make(map[string]int),
		buckets:       make(map[string]*tokenBucket),
		now:           time.Now,
	}
}

func (l *connLimiter) acquire(ip string) error {
	l.mu.Lock()
	defer l.mu.Unlock()

	if l.maxGlobal > 0 && l.activeGlobal >= l.maxGlobal {
		return ErrMaxConnectionsReached
	}
	if l.maxPerIP > 0 && l.activePerIP[ip] >= l.maxPerIP {
		return ErrRateLimitExceeded
	}
	if l.ratePerSec > 0 {
		now := l.now()
		if l.staleAfter > 0 && !l.lastSweep.IsZero() && now.Sub(l.lastSweep) >= l.staleAfter {
			l.sweepStaleLocked(now)
		}
		if l.lastSweep.IsZero() {
			l.lastSweep = now
		}

		b, ok := l.buckets[ip]
		if !ok {
			if l.maxTrackedIPs > 0 && len(l.buckets) >= l.maxTrackedIPs {
				l.evictLocked(now)
			}
			b = &tokenBucket{tokens: l.burst, lastTick: now, lastSeen: now}
			l.buckets[ip] = b
		} else {
			elapsed := now.Sub(b.lastTick).Seconds()
			if elapsed > 0 {
				b.tokens += elapsed * l.ratePerSec
				if b.tokens > l.burst {
					b.tokens = l.burst
				}
				b.lastTick = now
			}
			b.lastSeen = now
		}
		if b.tokens < 1.0 {
			return ErrRateLimitExceeded
		}
		b.tokens -= 1.0
	}

	l.activeGlobal++
	l.activePerIP[ip]++
	return nil
}

func (l *connLimiter) release(ip string) {
	l.mu.Lock()
	defer l.mu.Unlock()

	if l.activeGlobal > 0 {
		l.activeGlobal--
	}
	if cur := l.activePerIP[ip]; cur <= 1 {
		delete(l.activePerIP, ip)
		if b, ok := l.buckets[ip]; ok {
			b.lastSeen = l.now()
		}
	} else {
		l.activePerIP[ip] = cur - 1
	}
}

func (l *connLimiter) activeCount() int {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.activeGlobal
}

func (l *connLimiter) sweepStaleLocked(now time.Time) {
	for k, v := range l.buckets {
		if l.activePerIP[k] > 0 {
			continue
		}
		if now.Sub(v.lastSeen) >= l.staleAfter {
			delete(l.buckets, k)
		}
	}
	l.lastSweep = now
}

// evictLocked frees capacity for a new IP bucket by first removing stale inactive entries,
// then evicting the least-recently-seen inactive IP. Active IPs (activePerIP[k] > 0) are never evicted.
func (l *connLimiter) evictLocked(now time.Time) {
	l.sweepStaleLocked(now)
	if len(l.buckets) < l.maxTrackedIPs {
		return
	}

	var oldestKey string
	var oldestTime time.Time
	found := false
	for k, v := range l.buckets {
		if l.activePerIP[k] > 0 {
			continue
		}
		if !found || v.lastSeen.Before(oldestTime) {
			oldestKey = k
			oldestTime = v.lastSeen
			found = true
		}
	}
	if found {
		delete(l.buckets, oldestKey)
	}
}
