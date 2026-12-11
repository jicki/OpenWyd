package gateway

import (
	"errors"
	"sync"
	"time"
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
}

// connLimiter enforces global concurrency, per-IP concurrency, and per-IP token-bucket
// connection rate limiting.
type connLimiter struct {
	mu             sync.Mutex
	maxGlobal      int
	maxPerIP       int
	ratePerSec     float64
	burst          float64
	activeGlobal   int
	activePerIP    map[string]int
	buckets        map[string]*tokenBucket
}

func newConnLimiter(maxGlobal, maxPerIP int, ratePerSec float64, burst int) *connLimiter {
	if burst <= 0 && ratePerSec > 0 {
		burst = 1
	}
	return &connLimiter{
		maxGlobal:   maxGlobal,
		maxPerIP:    maxPerIP,
		ratePerSec:  ratePerSec,
		burst:       float64(burst),
		activePerIP: make(map[string]int),
		buckets:     make(map[string]*tokenBucket),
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
		now := time.Now()
		b, ok := l.buckets[ip]
		if !ok {
			b = &tokenBucket{tokens: l.burst, lastTick: now}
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
	} else {
		l.activePerIP[ip] = cur - 1
	}
}
